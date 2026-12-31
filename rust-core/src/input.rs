use super::*;
use moonlight_common::{
    proto::stream::control::input_batcher::ClientInputEvent as Input, types::control::*,
};
pub enum Command {
    Batched(Input),
    Raw(Packet),
}
impl Command {
    pub fn apply(
        self,
        s: &mut MoonlightStream,
    ) -> Result<(), moonlight_common::types::error::Error> {
        match self {
            Self::Raw(p) => s.send_raw(p),
            Self::Batched(p) => s.send_input(p),
        }
    }
}
#[repr(C)]
#[derive(Default)]
pub struct InputData {
    kind: u32,
    fields: [i32; 9],
    values: [f32; 5],
}
fn decode(d: &InputData) -> Option<Command> {
    let [a, b, c, e, f, g, h, i, j] = d.fields;
    let [x, y, z, major, minor] = d.values;
    let axis = |n: i32| n as f32 / 32767.;
    let input = match d.kind {
        1 => Input::MouseMoveRelative {
            delta_x: a as i16,
            delta_y: b as i16,
        },
        2 => Input::MouseMoveAbsolute {
            x: a as i16,
            y: b as i16,
            reference_width: c as i16,
            reference_height: e as i16,
        },
        3 => Input::MouseButton {
            action: MouseButtonAction::from_i8(a as i8)?,
            button: MouseButton::from_i32(b)?,
        },
        4 => Input::Keyboard {
            action: KeyAction::from_i8(b as i8)?,
            key_code: KeyCode(a as i16),
            modifiers: KeyModifiers::from_bits_retain(c as i8),
            flags: KeyFlags::empty(),
        },
        5 => Input::MouseScrollVertical { scroll_y: a as i16 },
        6 => Input::MouseScrollHorizontal { scroll_x: a as i16 },
        7 => Input::Touch {
            event_type: TouchEventType::from_u8(a as u8)?,
            pointer_id: b as u32,
            rotation: (c != 65535).then_some(c as u16),
            x,
            y,
            pressure_or_distance: z,
            contact_area_minor: minor,
            contact_area_major: major,
        },
        8 => {
            return Some(Command::Raw(Packet::controller_state(
                ActiveGamepads::from_bits_retain(b as u16),
                a as i16,
                ControllerButtons::from_bits_retain(c as u32),
                e as f32 / 255.,
                f as f32 / 255.,
                axis(g),
                axis(h),
                axis(i),
                axis(j),
            )));
        }
        9 => {
            return Some(Command::Raw(Packet::ControllerArrival {
                controller_number: a as u8,
                ty: ControllerType::from_u8(c as u8).unwrap_or(ControllerType::Unknown),
                capabilities: ControllerCapabilities::from_bits_retain(f as u16),
                supported_buttons: ControllerButtons::from_bits_retain(e as u32),
            }));
        }
        10 => {
            return Some(Command::Raw(Packet::ControllerMotion {
                controller_number: a as u8,
                motion_type: MotionType::from_u8(b as u8)?,
                reserved: [0; 2],
                x,
                y,
                z,
            }));
        }
        11 => {
            return Some(Command::Raw(Packet::ControllerTouch {
                controller_number: a as u8,
                event_type: TouchEventType::from_u8(b as u8)?,
                pointer_id: c as u32,
                zero: 0,
                touchpad_index: 0,
                x,
                y,
                pressure: z,
            }));
        }
        _ => return None,
    };
    Some(Command::Batched(input))
}
fn send(cmd: Command) -> i32 {
    let Ok(running) = RUNNING.lock() else {
        return -1;
    };
    let Some(r) = running.as_ref() else {
        return -1;
    };
    if r.tx.try_send(cmd).is_err() {
        // Do not keep a session alive with a potentially lost key-up event.
        FAILED.store(true, Release);
        return -1;
    }
    0
}
/// # Safety
/// The caller lends one initialized InputData for this call only.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ml_rs_input(data: *const InputData) -> i32 {
    if data.is_null() {
        return -1;
    }
    decode(unsafe { &*data }).map_or(-1, send)
}
/// # Safety
/// text points to len readable bytes for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ml_rs_text(text: *const u8, len: u32) -> i32 {
    if text.is_null() || len > 4096 {
        return -1;
    }
    let Ok(s) = std::str::from_utf8(unsafe { std::slice::from_raw_parts(text, len as usize) })
    else {
        return -1;
    };
    for ch in s.chars() {
        let mut buf = [0; 4];
        let Some(p) = Packet::text(ch.encode_utf8(&mut buf)) else {
            return -1;
        };
        if send(Command::Raw(p)) != 0 {
            return -1;
        }
    }
    0
}
#[test]
fn controller_axis_and_neutral() {
    let mut d = InputData {
        kind: 8,
        ..Default::default()
    };
    d.fields[1] = 1;
    d.fields[5] = 16384;
    for n in [16384, 0, -16384] {
        d.fields[5] = n;
        let Some(Command::Raw(Packet::ControllerState {
            left_stick_x,
            active_gamepad_mask,
            ..
        })) = decode(&d)
        else {
            panic!("missing gamepad")
        };
        assert_eq!(i32::from(left_stick_x), n);
        assert_eq!(active_gamepad_mask.bits(), 1);
    }
}
