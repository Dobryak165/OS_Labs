#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include "Chat.h"

int send_all(int fd, const char *str) {
    size_t bytes_left = strlen(str);
    while (bytes_left > 0) {
        ssize_t bytes = send(fd, str, bytes_left, MSG_NOSIGNAL);
        if (bytes < 0 && errno == EINTR) continue;
        if (bytes <= 0) return 0;
        str += bytes;
        bytes_left -= (size_t)bytes;
    }
    return 1;
}

int main(int argc, char *argv[]) {
    int port;
    if (argc != 4 || !read_number(argv[2], 1, 65535, &port) ||
        !valid_login(argv[3])) {
        my_print("Использование: ./client <IPv4> <порт> <логин>\n");
        return 1;
    }

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, argv[1], &addr.sin_addr) != 1) {
        my_print("Неверный IPv4-адрес\n");
        return 1;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == -1) {
        my_print("Ошибка socket\n");
        return 1;
    }
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
        my_print("Ошибка connect\n");
        close(fd);
        return 1;
    }

    char login[MAX_LOGIN + 8] = "login ";
    strcat(login, argv[3]);
    strcat(login, "\n");
    if (!send_all(fd, login)) {
        close(fd);
        return 1;
    }

    my_print("msg <логин> <текст>\n");
    my_print("delay <секунды> <логин> <текст>\n");
    my_print("quit — выход\n");

    char line[MAX_LINE + 2];
    int length = 0, invalid = 0, waiting = 0;
    int status = 0;

    while (1) {
        struct pollfd fds[2] = {
            {fd, POLLIN, 0},
            {waiting ? -1 : 0, POLLIN, 0}
        };
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR) continue;
            status = 1;
            break;
        }

        if (fds[0].revents & (POLLIN | POLLHUP)) {
            char buf[4097];
            ssize_t bytes = recv(fd, buf, sizeof(buf) - 1, 0);
            if (bytes < 0 && errno == EINTR) continue;
            if (bytes <= 0) {
                if (bytes < 0) status = 1;
                break;
            }
            buf[bytes] = '\0';
            my_print(buf);
        }
        if (fds[0].revents & (POLLERR | POLLNVAL)) {
            status = 1;
            break;
        }
        if (fds[1].revents & (POLLERR | POLLNVAL)) {
            status = 1;
            break;
        }

        if (fds[1].revents & (POLLIN | POLLHUP)) {
            char buf[1024];
            ssize_t bytes = read(0, buf, sizeof(buf));
            if (bytes < 0 && errno == EINTR) continue;
            if (bytes < 0) {
                status = 1;
                break;
            }
            if (bytes == 0) {
                if (length > 0 && !invalid) {
                    line[length++] = '\n';
                    line[length] = '\0';
                    if (!send_all(fd, line)) { status = 1; break; }
                    if (strcmp(line, "quit\n") == 0) waiting = 1;
                }
                if (!waiting && !send_all(fd, "quit\n")) { status = 1; break; }
                waiting = 1;
                continue;
            }

            for (ssize_t i = 0; i < bytes && !waiting; i++) {
                char ch = buf[i];
                if (ch == '\n') {
                    if (invalid) {
                        my_print("Слишком длинная или неверная команда\n");
                    } else {
                        line[length++] = '\n';
                        line[length] = '\0';
                        if (!send_all(fd, line)) {
                            status = 1;
                            waiting = 1;
                            break;
                        }
                        if (strcmp(line, "quit\n") == 0) waiting = 1;
                    }
                    length = 0;
                    invalid = 0;
                } else if (ch == '\0' || length == MAX_LINE) {
                    invalid = 1;
                } else {
                    line[length++] = ch;
                }
            }
            if (status != 0) break;
        }
    }
    close(fd);
    my_print("Соединение закрыто\n");
    return status;
}
