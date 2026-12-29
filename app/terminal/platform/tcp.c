/* 带连接超时和收发超时的 TCP 平台连接。 */
#include "platform/network.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int connect_server(const struct platform_config *server)
{
	struct sockaddr_in peer = { .sin_family = AF_INET };
	struct timeval timeout = { .tv_sec = 2 };
	struct pollfd wait;
	int fd, flags, error, ready;
	socklen_t length = sizeof(error);

	if (!server->enabled || inet_pton(AF_INET, server->ip, &peer.sin_addr) != 1) {
		errno = EINVAL;
		return -1;
	}
	peer.sin_port = htons(server->port);
	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	/* 连接阶段使用非阻塞模式限定等待时间，连接成功后为收发设置超时。 */
	flags = fcntl(fd, F_GETFL);
	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
		goto fail;
	if (connect(fd, (struct sockaddr *)&peer, sizeof(peer)) < 0) {
		wait.fd = fd;
		wait.events = POLLOUT;
		if (errno != EINPROGRESS)
			goto fail;
		ready = poll(&wait, 1, 1500);
		if (!ready)
			errno = ETIMEDOUT;
		if (ready <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length))
			goto fail;
		if (error) {
			errno = error;
			goto fail;
		}
	}
	if (fcntl(fd, F_SETFL, flags) ||
	    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) ||
	    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)))
		goto fail;
	return fd;
fail:
	error = errno;
	close(fd);
	errno = error;
	return -1;
}
