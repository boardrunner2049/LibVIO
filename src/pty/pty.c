#include <vio/pty.h>
#include "../internal.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int api_pty_fd_gen_impl(const char *dev_name) {
    const char *dir = getenv("LIBVIO_PTY_DIR");
    if (!dir || !*dir) dir = "/tmp";
    if (!dev_name || !*dev_name) dev_name = getenv("LIBVIO_PTY_DEFAULT");
    if (!dev_name || !*dev_name) dev_name = "usart1";  /* legacy no-argument calls */
    if (dir[0] != '/' || strchr(dev_name, '/')) {
        errno = EINVAL;
        return -1;
    }
    char path[PATH_MAX];
    int len = snprintf(path, sizeof(path), "%s/%s_pty", dir, dev_name);
    if (len < 0 || (size_t)len >= sizeof(path)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return open(path, O_RDWR | O_NOCTTY | O_NONBLOCK);
}

// Sends a single byte to the pseudo-terminal fd (blocking write)
void api_pty_write_req(int fd, uint8_t value) {
        if (write(fd, &value, 1) < 0) {
            VIO_ERROR("pty", "write() to PTY failed: %s", strerror(errno));
        }
}

/**
 * @brief Attempts to read a single byte from the PTY file descriptor
 * in a non-blocking manner.
 * @param fd The file descriptor for the PTY.
 * @param buff A pointer to a uint8_t where the read byte will be stored.
 * @return 1 on success (a byte was read and stored in out_byte).
 * 0 if no data was available to read.
 * -1 on a critical error.
 */
int api_pty_read_nonblock(int fd, uint8_t *buff) {
    ssize_t n = read(fd, buff, 1);

    if (n == 1) {
        // Success: We read exactly one byte.
        return 1;
    } else if (n == -1) {
        // An error occurred. Check if it was because the buffer was empty.
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        } else {
            VIO_ERROR("pty", "critical PTY read error: %s", strerror(errno));
            return -1;
        }
    }
    return -1;
}
