// The webOS 32-bit SDK exports glibc through 2.12. Rust's ARMv7 std
// expects getauxval (2.16). Read the process's own native-word aux vector.
// No system overrides or changes to the target libc are required.
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <elf.h>

unsigned long __wrap_getauxval(unsigned long key) {
    int saved = errno;
    int fd = open("/proc/self/auxv", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    unsigned long pair[2];
    for (;;) {
        ssize_t n = read(fd, pair, sizeof(pair));
        if (n < 0 && errno == EINTR) continue;
        if (n != sizeof(pair) || pair[0] == AT_NULL) break;
        if (pair[0] == key) {
            close(fd);
            errno = saved;
            return pair[1];
        }
    }
    close(fd);
    errno = ENOENT;
    return 0;
}
