// Build on Windows with g++ motion35.cpp -o motion35.exe -O2 -lopengl32 -lgdi32 -lwinmm
// Usage: motion35 600 --continuous. Escape closes the foreground test window.
// Standalone, silent OpenGL motion chart. No network, files or remote input.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <mmsystem.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cstdint>
static int W,H;
static bool continuous;
static GLuint mesh,smallFont,bigFont;
static uint32_t randState=94031;
static float rnd(){ randState=randState*1664525u+1013904223u; return (randState>>8)/16777216.f; }
static void quad(float x,float y,float w,float h,float z=0) {
    glVertex3f(x,y,z); glVertex3f(x+w,y,z); glVertex3f(x+w,y+h,z); glVertex3f(x,y+h,z);
}
static void rgb(unsigned c){glColor3ub(c>>16,(c>>8)&255,c&255);}
static void build() {
    mesh=glGenLists(1); glNewList(mesh,GL_COMPILE);
    glBegin(GL_QUADS);
    for(int i=0;i<96;i++){
        float z=-i*4.0f;
        rgb(i%2?0x142b44:0x1b3552);
        glVertex3f(-55,-3,z);glVertex3f(55,-3,z);glVertex3f(55,-3,z-4);glVertex3f(-55,-3,z-4);
        for(int j=-4;j<=4;j++) {
            float x=j*1.9f;
            rgb(j==0?0xffcd82:0x83dfe9);
            glVertex3f(x,-2.99f,z); glVertex3f(x+.06f,-2.99f,z);glVertex3f(x+.06f,-2.99f,z-2.4f);glVertex3f(x,-2.99f,z-2.4f);
        }
        if(i%2)continue;
        for(int s:{-1,1}) for(int row=0;row<4;row++){
            float x=(9.0f+row*7.8f)*s;
            float y=-3,h=4+rnd()*(10+row*8),w=4+rnd()*3, dep=4+rnd()*3;
            float a= s<0?x-w:x;
            float r=rnd();
            rgb(r<.33?0x14223e:r<.66?0x202e53:0x24213b);
            quad(a,y,w,h,z);
            rgb(r<.33?0x304460:r<.66?0x334977:0x543950);
            glVertex3f(x,y,z);glVertex3f(x,y,z-dep);glVertex3f(x,y+h,z-dep);glVertex3f(x,y+h,z);
            unsigned accents[]={0x42dcca,0xffb678,0xf26479,0x86a8ff,0xf7de94};
            unsigned col=accents[int(rnd()*5)];
            rgb(col);quad(a,y+h-.25f,w,.18f,z+.02f);
            float k=x-s*.025f;
            for(float f=.48f;f<h-.72f;f+=.87f)for(int j=0;j<6;j++){
                float c=rnd();
                rgb(c>.92?0xffffe3:c>.5?col:0x111b31);
                quad(a+w*(j+.18f)/6,y+f,w*.104f,.4f,z+.024f);
                float dz=z-dep*(j+.25f)/6;
                rgb(rnd()>.56?col:0x18263f);
                glVertex3f(k,y+f,dz);glVertex3f(k,y+f,dz-dep*.108f);
                glVertex3f(k,y+f+.38f,dz-dep*.108f);glVertex3f(k,y+f+.38f,dz);
            }
            if(row==0) {
                rgb(col);quad(x-(s==1?.65f:0),-2.4f,.65f,4.6f,z+.03f);
                rgb(0xf1faff);quad(x-(s==1?1.0f:.15f),-1.7f,1.15f,.17f,z+.05f);
            }
        }
    }
    glEnd();glEndList();
}
static GLuint font(HDC dc,int sz,int weight){
    HFONT f=CreateFontA(-sz,0,0,0,weight,FALSE,FALSE,FALSE,ANSI_CHARSET,OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,"Segoe UI");
    HGDIOBJ old=SelectObject(dc,f); GLuint id=glGenLists(96);
    wglUseFontBitmapsA(dc,32,96,id);SelectObject(dc,old);DeleteObject(f);return id;
}
static void txt(int x,int y,GLuint id,const char *s,unsigned col){
    rgb(col); glRasterPos2i(x,y); glListBase(id-32); glCallLists((GLsizei)strlen(s),GL_UNSIGNED_BYTE,s);
}
static void flat(){
    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);glLoadIdentity();glOrtho(0,W,0,H,-1,1);
    glMatrixMode(GL_MODELVIEW);glLoadIdentity();
}
static void paint(double t,int fps,int seconds){
    double phase=fmod(t,30.0);
    double travel=phase<10?0:phase<20?(phase-10)*6.4:64+(phase-20)*32;
    double wave=phase<10?0:phase<20?sin((phase-10)*.62831853):sin((phase-20)*1.88495559);
    double yaw=wave*(phase<20?6:37);
    if(continuous) {
        travel=fmod(t*38.4,384.);
        wave=sin(t*1.88495559);
        yaw=wave*37;
    }
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    flat();
    glBegin(GL_QUADS); rgb(0xff9266);glVertex2f(0,H*.44);glVertex2f(W,H*.44);
    rgb(0x192558);glVertex2f(W,H);glVertex2f(0,H);glEnd();
    glBegin(GL_TRIANGLE_FAN);
    float sx=W*.52f-H*.008f*yaw,sy=H*.635f;
    rgb(0xfff6bb);glVertex2f(sx,sy);rgb(0xffdc98);
    for(int i=0;i<=96;i++)glVertex2d(sx+.086*H*cos(i*6.2831853/96),sy+.086*H*sin(i*6.2831853/96));
    glEnd();
    glMatrixMode(GL_PROJECTION);glLoadIdentity();
    double r=(double)W/H;
    glFrustum(-r*.058,r*.058,-.058,.058,.1,175);
    glMatrixMode(GL_MODELVIEW);glLoadIdentity(); glRotated(-3,1,0,0);glRotated(yaw,0,1,0);
    glTranslated(wave*1.65,-.15,travel+2.5);
    glEnable(GL_DEPTH_TEST);glEnable(GL_FOG);GLfloat fc[]={.84f,.45f,.50f,1};
    glFogfv(GL_FOG_COLOR,fc);glFogi(GL_FOG_MODE,GL_LINEAR);glFogf(GL_FOG_START,20);glFogf(GL_FOG_END,150);
    glCallList(mesh);
    if(travel>180){glTranslated(0,0,-384);glCallList(mesh);}
    glDisable(GL_FOG);
    flat();
    float u=H/1080.f; int l=(int)(W*.5f-H*.7f);
    glBegin(GL_QUADS);
    rgb(0x091527);quad(0,0,W,104*u);quad(0,H-92*u,W,92*u);
    rgb(0x18324b);quad(0,104*u,W,6*u);
    unsigned accent=phase<10?0x77f3dd:phase<20?0xffd27d:0xff808e;
    if(continuous)accent=0x77f3dd;
    rgb(accent);quad(0,104*u,W*phase/30.,6*u);
    if(!continuous)for(int j=0;j<3;j++){rgb(j==int(phase/10)?accent:0x556578);quad(W/2+(j-1)*64*u-25*u,H-51*u,50*u,8*u);}
    for(int i=0;i<88;i++){rgb(i%2?0x181f33:0xf3f6ff);quad(W/2-132*u+i*3*u,33*u,3*u,34*u);}
    glEnd();
    txt(l,H-57*u,smallFont,"MOONLIGHT   /   STANBYME     +     3.5",0xeef3fe);
    char b[200];
    snprintf(b,sizeof b,"LOOP %02d    %02d / 30 s",int(t/30)+1,int(phase));
    txt(W-l-289*u,H-57*u,smallFont,b,0xbad3f8);
    txt(l,36*u,bigFont,continuous?"CONTINUOUS PAN":phase<10?"01   STILL":phase<20?"02   CRUISE":"03   FAST PAN",accent);
    snprintf(b,sizeof b,"PC DRAW   %d FPS     %02d:%02d",fps,int(t/60),(int)t%60);
    txt(W-l-400*u,39*u,smallFont,b,0xf6f9ff);
    (void)seconds;
}
static LRESULT CALLBACK windowProc(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_CLOSE || (m==WM_KEYDOWN && w==VK_ESCAPE)){PostQuitMessage(0);return 0;}
    if(m==WM_SETCURSOR){SetCursor(nullptr);return TRUE;}
    return DefWindowProc(h,m,w,l);
}
int main(int argc,char **argv){
    continuous = argc==3 && !strcmp(argv[2],"--continuous");
    if(argc!=2 && !continuous) {
        fprintf(stderr,"Usage: motion35 seconds [--continuous]\n");
        return 2;
    }
    int seconds=atoi(argv[1]); if(seconds<1||seconds>1860)return 3;
    SetProcessDPIAware();
    W=GetSystemMetrics(SM_CXSCREEN);H=GetSystemMetrics(SM_CYSCREEN);
    HINSTANCE inst=GetModuleHandle(NULL);
    WNDCLASSA wc={};wc.style=CS_OWNDC;wc.hInstance=inst;wc.lpfnWndProc=windowProc;
    wc.lpszClassName="MLMotionScreen35";wc.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassA(&wc); if(FindWindowA(wc.lpszClassName,NULL))return 5;
    HWND h=CreateWindowExA(WS_EX_TOPMOST,wc.lpszClassName,"Moonlight motion test - Esc to exit",WS_POPUP,0,0,W,H,NULL,NULL,inst,NULL);
    HDC dc=GetDC(h); PIXELFORMATDESCRIPTOR p={};
    p.nSize=sizeof(p);p.nVersion=1; p.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER;
    p.iPixelType=PFD_TYPE_RGBA; p.cColorBits=32;p.cDepthBits=24;
    int n=ChoosePixelFormat(dc,&p); if(!n||!SetPixelFormat(dc,n,&p))return 6;
    HGLRC ctx=wglCreateContext(dc);if(!ctx||!wglMakeCurrent(dc,ctx))return 7;
    glViewport(0,0,W,H); build();smallFont=font(dc,H*25/1080,600); bigFont=font(dc,H*38/1080,700);
    paint(0,0,seconds);SwapBuffers(dc);
    ShowWindow(h,SW_SHOW); ShowWindow(h,SW_SHOW); SetWindowPos(h,HWND_TOPMOST,0,0,W,H,SWP_SHOWWINDOW);SetForegroundWindow(h);UpdateWindow(h);
    LARGE_INTEGER base,freq,now;QueryPerformanceFrequency(&freq);QueryPerformanceCounter(&base);
    timeBeginPeriod(1);
    double prev=0,next=0;int frames=0, fps=0; MSG msg={};
    printf("START %d %d %llu\n",W,H,(unsigned long long)GetTickCount64());fflush(stdout);
    for(;;){
        while(PeekMessage(&msg,NULL,0,0,PM_REMOVE)){if(msg.message==WM_QUIT)goto end;TranslateMessage(&msg);DispatchMessage(&msg);}
        QueryPerformanceCounter(&now); double t=(now.QuadPart-base.QuadPart)/(double)freq.QuadPart;
        if(t>=seconds)break;
        if(t<next){Sleep(1);continue;}
        paint(t,fps,seconds); SwapBuffers(dc);++frames;
        next+=1./60.;if(t-next>.05)next=t+1./60.;
        if(t-prev>=1.0){
            fps=(int)round(frames/(t-prev));printf("%.3f %d %d\n",t,fps,IsWindowVisible(h)?(GetForegroundWindow()==h?2:1):0);fflush(stdout);
            frames=0;prev=t;
        }
    }
end:
    timeEndPeriod(1);wglMakeCurrent(NULL,NULL);wglDeleteContext(ctx);ReleaseDC(h,dc);DestroyWindow(h);return 0;
}
