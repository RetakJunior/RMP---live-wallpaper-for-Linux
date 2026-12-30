#define _POSIX_C_SOURCE 200809L

#include "ipc.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int rmp_ipc_server_open(const char *path) {
    if (!path || !*path) return -1;

    /* Remove stale socket file if not active */
    char test_reply[64];
    if (rmp_ipc_send("ping", test_reply, sizeof(test_reply)) == 0) {
        return -2; /* Already running */
    }
    unlink(path);

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    rmp_strlcpy(addr.sun_path, path, sizeof(addr.sun_path));

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 8) != 0) {
        close(fd);
        unlink(path);
        return -1;
    }
    return fd;
}

void rmp_ipc_server_close(int fd, const char *path) {
    if (fd >= 0) close(fd);
    if (path && *path) unlink(path);
}

void rmp_ipc_server_handle(int server_fd, RmpIpcHandler handler, void *userdata) {
    for (;;) {
        int cfd = accept(server_fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            break;
        }

        char buf[RMP_MAX_LINE];
        ssize_t n = read(cfd, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            char *cmd = rmp_trim(buf);
            char reply[RMP_MAX_LINE * 2];
            reply[0] = '\0';
            handler(cmd, reply, sizeof(reply), userdata);
            if (reply[0]) {
                size_t rlen = strlen(reply);
                ssize_t w = write(cfd, reply, rlen);
                (void)w;
                if (reply[rlen - 1] != '\n') {
                    w = write(cfd, "\n", 1);
                    (void)w;
                }
            }
        }
        close(cfd);
    }
}

int rmp_ipc_send(const char *cmd, char *reply, size_t reply_len) {
    if (!cmd) return -1;
    char path[RMP_MAX_PATH];
    if (rmp_get_socket_path(path, sizeof(path)) != 0) return -1;

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    rmp_strlcpy(addr.sun_path, path, sizeof(addr.sun_path));

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }

    size_t clen = strlen(cmd);
    if (write(fd, cmd, clen) < 0 || write(fd, "\n", 1) < 0) {
        close(fd);
        return -1;
    }
    shutdown(fd, SHUT_WR);

    if (reply && reply_len > 0) {
        size_t total = 0;
        while (total + 1 < reply_len) {
            ssize_t n = read(fd, reply + total, reply_len - 1 - total);
            if (n <= 0) break;
            total += (size_t)n;
        }
        reply[total] = '\0';
    }
    close(fd);
    return 0;
}
