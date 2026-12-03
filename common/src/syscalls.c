/* Minimal newlib stubs. _sbrk comes from nosys.specs.
 * _write is weak: an example that has an output (USB CDC) provides its own. */
#include <errno.h>
#include <sys/stat.h>

int _close(int fd) { (void)fd; return -1; }
int _fstat(int fd, struct stat *st) { (void)fd; st->st_mode = S_IFCHR; return 0; }
int _isatty(int fd) { (void)fd; return 1; }
int _lseek(int fd, int off, int dir) { (void)fd; (void)off; (void)dir; return 0; }
int _read(int fd, char *buf, int len) { (void)fd; (void)buf; (void)len; errno = ENOSYS; return -1; }
__attribute__((weak)) int _write(int fd, const char *buf, int len) { (void)fd; (void)buf; return len; }
/* abort() -> raise() needs these; there is no process to signal */
int _getpid(void) { return 1; }
int _kill(int pid, int sig) { (void)pid; (void)sig; errno = EINVAL; return -1; }
