# Keep the moonlight-common-c pin pristine. Change just its loss-triggered retry
# path, leaving startup, decoder refresh, RFI and the final drop-limit fallback alone.
function(moonlight_make_limited_source core_dir output)
    set(input "${core_dir}/src/VideoDepacketizer.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input}")
    file(READ "${input}" code)

    # Refuse to patch ambiguous or missing sites after a dependency update.
    function(ml_idr_replace_one before after)
        string(FIND "${code}" "${before}" first)
        string(FIND "${code}" "${before}" last REVERSE)
        if(first EQUAL -1 OR NOT first EQUAL last)
            message(FATAL_ERROR "Review IDR retry integration in ${input} before upgrading moonlight-common-c")
        endif()
        string(REPLACE "${before}" "${after}" code "${code}")
        set(code "${code}" PARENT_SCOPE)
    endfunction()

    ml_idr_replace_one("static bool waitingForNextSuccessfulFrame;"
                "static bool waitingForNextSuccessfulFrame;\nstatic idr_retry_t lossRetry;\nstatic bool labLimit = true;\nstatic atomic_uint labRequests;\nvoid ml_lab_limit(bool on) { labLimit = on; labRequests = 0; }\nunsigned ml_lab_requests(void) { return atomic_exchange(&labRequests, 0); }")
    ml_idr_replace_one("void initializeVideoDepacketizer(int pktSize) {"
                "void initializeVideoDepacketizer(int pktSize) {\n    memset(&lossRetry, 0, sizeof(lossRetry));")
    ml_idr_replace_one("if (waitingForIdrFrame || waitingForRefInvalFrame) {"
                "if (!waitingForIdrFrame) memset(&lossRetry, 0, sizeof(lossRetry));\n        if (waitingForIdrFrame || waitingForRefInvalFrame) {")
    ml_idr_replace_one("if (waitingForNextSuccessfulFrame) {"
                "if (labLimit ? idr_retry_due(&lossRetry, waitingForNextSuccessfulFrame, PltGetMillis()) : waitingForNextSuccessfulFrame) {\n                    labRequests++;")

    file(CONFIGURE OUTPUT "${output}" CONTENT "#include <stdatomic.h>\n#include \"idr_retry.h\"\n@code@" @ONLY)
endfunction()

function(moonlight_limit_idr_retries)
    get_target_property(core_dir moonlight-common-c SOURCE_DIR)
    get_target_property(sources moonlight-common-c SOURCES)
    set(output "${CMAKE_CURRENT_BINARY_DIR}/VideoDepacketizerLimited.c")
    moonlight_make_limited_source("${core_dir}" "${output}")
    set(originals "${sources}")
    list(FILTER originals INCLUDE REGEX "(^|/)VideoDepacketizer[.]c$")
    list(LENGTH originals count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "Expected one VideoDepacketizer.c in moonlight-common-c")
    endif()
    list(REMOVE_ITEM sources "${originals}")
    set_property(TARGET moonlight-common-c PROPERTY SOURCES ${sources} "${output}")
    target_include_directories(moonlight-common-c PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/app/stream/video")
endfunction()
