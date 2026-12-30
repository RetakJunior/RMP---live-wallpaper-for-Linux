#ifndef RMP_IPC_H
#define RMP_IPC_H

#include "rmp.h"

/* Create listening Unix domain socket server; returns fd or -1 */
int rmp_ipc_server_open(const char *path);

/* Close & remove server socket */
void rmp_ipc_server_close(int fd, const char *path);

/* Accept a client, read one command line, call handler, write response, close client. */
typedef void (*RmpIpcHandler)(const char *cmd, char *reply, size_t reply_len, void *userdata);
void rmp_ipc_server_handle(int server_fd, RmpIpcHandler handler, void *userdata);

/* Send a command to the running daemon; returns 0 on success */
int rmp_ipc_send(const char *cmd, char *reply, size_t reply_len);

#endif /* RMP_IPC_H */
