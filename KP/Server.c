#define _POSIX_C_SOURCE 200809L

#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <fcntl.h>
#include <time.h>
#include <signal.h>
#include "Chat.h"

#define MAX_CLIENTS 32
#define MAX_MESSAGES 256
#define OUTPUT_SIZE 16384

typedef struct {
    int fd;
    char login[MAX_LOGIN + 1];
    char input[MAX_LINE + 1];
    int input_len;
    int invalid;
    char output[OUTPUT_SIZE];
    size_t output_len;
    int closing;
} Client;

typedef struct {
    int active;
    int delayed;
    int ready;
    long long send_time;
    unsigned long long number;
    char from[MAX_LOGIN + 1];
    char to[MAX_LOGIN + 1];
    char text[MAX_TEXT + 1];
} Message;

Client clients[MAX_CLIENTS];
Message messages[MAX_MESSAGES];
unsigned long long next_number = 1;
volatile sig_atomic_t running = 1;

void stop_server(int sig) {
    (void)sig;
    running = 0;
}

long long get_time_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == -1) {
        my_print("Ошибка clock_gettime\n");
        exit(1);
    }
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL);
    if (flags == -1) return 0;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK) != -1;
}

void disconnect_client(int id) {
    if (clients[id].fd == -1) return;
    close(clients[id].fd);
    memset(&clients[id], 0, sizeof(Client));
    clients[id].fd = -1;
}

int find_client(const char *login) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd != -1 && clients[i].login[0] && !clients[i].closing && strcmp(clients[i].login, login) == 0) return i;
    }
    return -1;
}

int queue_text(int id, const char *text) {
    Client *client = &clients[id];
    size_t len = strlen(text);
    if (len > sizeof(client->output) - client->output_len) return 0;
    memcpy(client->output + client->output_len, text, len);
    client->output_len += len;
    return 1;
}

void reply(int id, const char *text) {
    if (!queue_text(id, text)) disconnect_client(id);
}

int add_message(const char *from, const char *to, const char *text, int delay) {
    for (int i = 0; i < MAX_MESSAGES; i++) {
        if (messages[i].active) continue;
        Message *msg = &messages[i];
        msg->active = 1;
        msg->delayed = delay > 0;
        msg->ready = delay == 0;
        msg->send_time = get_time_ms() + (long long)delay * 1000;
        msg->number = next_number++;
        strcpy(msg->from, from);
        strcpy(msg->to, to);
        strcpy(msg->text, text);
        return 1;
    }
    return 0;
}

void log_message(const char *action, const Message *msg) {
    my_print(action);
    my_print(msg->from);
    my_print(" -> ");
    my_print(msg->to);
    my_print("\n");
}

void deliver_messages(void) {
    long long now = get_time_ms();
    for (int i = 0; i < MAX_MESSAGES; i++) {
        Message *msg = &messages[i];
        if (msg->active && !msg->ready && now >= msg->send_time) {
            msg->ready = 1;
            log_message("Таймер истёк: ", msg);
        }
    }

    for (int id = 0; id < MAX_CLIENTS; id++) {
        if (clients[id].fd == -1 || !clients[id].login[0] ||
            clients[id].closing) continue;

        while (1) {
            int best = -1;
            for (int i = 0; i < MAX_MESSAGES; i++) {
                Message *msg = &messages[i];
                if (!msg->active || !msg->ready ||
                    strcmp(msg->to, clients[id].login) != 0) continue;
                if (best == -1 || msg->send_time < messages[best].send_time || (msg->send_time == messages[best].send_time && msg->number < messages[best].number)) best = i;
            }
            if (best == -1) break;

            Message *msg = &messages[best];
            char answer[MAX_LINE + 1];
            strcpy(answer, msg->delayed ? "[Отложенное] " : "[Сообщение] ");
            strcat(answer, msg->from);
            strcat(answer, ": ");
            strcat(answer, msg->text);
            strcat(answer, "\n");

            if (!queue_text(id, answer)) break;
            log_message("В очередь соединения: ", msg);
            msg->active = 0;
        }
    }
}

int next_timeout(void) {
    long long now = get_time_ms();
    int timeout = 1000;
    for (int i = 0; i < MAX_MESSAGES; i++) {
        if (!messages[i].active || messages[i].ready) continue;
        long long left = messages[i].send_time - now;
        if (left <= 0) return 0;
        if (left < timeout) timeout = (int)left;
    }
    return timeout;
}

void process_command(int id, char *line) {
    Client *client = &clients[id];
    char *rest = line;
    char *command = next_word(&rest);

    if (strcmp(command, "quit") == 0 && !*skip_spaces(rest)) {
        client->closing = 1;
        reply(id, "BYE\n");
        return;
    }

    if (!client->login[0]) {
        char *login = next_word(&rest);
        if (strcmp(command, "login") != 0 || !valid_login(login) ||
            *skip_spaces(rest)) {
            reply(id, "ERR нужен login <имя>\n");
            return;
        }
        if (find_client(login) != -1) {
            client->closing = 1;
            reply(id, "ERR логин уже занят\n");
            return;
        }
        strcpy(client->login, login);
        reply(id, "OK вход выполнен\n");
        return;
    }

    int delay = 0;
    if (strcmp(command, "delay") == 0) {
        if (!read_number(next_word(&rest), 1, MAX_DELAY, &delay)) {
            reply(id, "ERR задержка: 1..604800 секунд\n");
            return;
        }
    } else if (strcmp(command, "msg") != 0) {
        reply(id, "ERR команды: msg, delay, quit\n");
        return;
    }

    char *to = next_word(&rest);
    char *text = skip_spaces(rest);
    if (!valid_login(to) || !*text || strlen(text) > MAX_TEXT) {
        reply(id, "ERR неверный получатель или текст (1..512 байт)\n");
        return;
    }

    if (!add_message(client->login, to, text, delay)) {
        reply(id, "ERR очередь сообщений заполнена\n");
        return;
    }
    if (delay > 0) reply(id, "OK отложенное сообщение принято\n");
    else reply(id, "OK сообщение принято\n");
}

void read_client(int id) {
    Client *client = &clients[id];
    char buf[4096];
    ssize_t bytes = recv(client->fd, buf, sizeof(buf), 0);
    if (bytes < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) return;
    if (bytes <= 0) {
        disconnect_client(id);
        return;
    }

    for (ssize_t i = 0; i < bytes && client->fd != -1 && !client->closing; i++) {
        char ch = buf[i];
        if (ch == '\n') {
            if (client->invalid) {
                reply(id, "ERR слишком длинная или неверная строка\n");
            } else {
                if (client->input_len > 0 && client->input[client->input_len - 1] == '\r')
                    client->input_len--;
                client->input[client->input_len] = '\0';
                process_command(id, client->input);
            }
            client->input_len = 0;
            client->invalid = 0;
        } else if (ch == '\0' || client->input_len == MAX_LINE) {
            client->invalid = 1;
        } else {
            client->input[client->input_len++] = ch;
        }
    }
}

void write_client(int id) {
    Client *client = &clients[id];
    if (client->output_len == 0) return;
    ssize_t bytes = send(client->fd, client->output, client->output_len, MSG_NOSIGNAL);
    if (bytes < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) return;
    if (bytes <= 0) {
        disconnect_client(id);
        return;
    }
    client->output_len -= (size_t)bytes;
    memmove(client->output, client->output + bytes, client->output_len);
}

void accept_client(int server_fd) {
    int fd = accept(server_fd, NULL, NULL);
    if (fd == -1) return;
    if (!set_nonblock(fd)) {
        close(fd);
        return;
    }
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd == -1) {
            clients[i].fd = fd;
            return;
        }
    }
    const char *error = "ERR сервер заполнен\n";
    send(fd, error, strlen(error), MSG_NOSIGNAL);
    close(fd);
}

int main(int argc, char *argv[]) {
    int port;
    if (argc != 2 || !read_number(argv[1], 1, 65535, &port)) {
        my_print("Использование: ./server <порт>\n");
        return 1;
    }
    for (int i = 0; i < MAX_CLIENTS; i++) clients[i].fd = -1;

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        my_print("Ошибка socket\n");
        return 1;
    }
    int reuse = 1;
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) == -1 ||
        bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) == -1 ||
        listen(server_fd, MAX_CLIENTS) == -1 || !set_nonblock(server_fd)) {
        my_print("Ошибка настройки серверного сокета\n");
        close(server_fd);
        return 1;
    }

    struct sigaction action = {0};
    action.sa_handler = stop_server;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    my_print("Сервер запущен\n");

    int status = 0;
    while (running) {
        deliver_messages();

        struct pollfd fds[MAX_CLIENTS + 1];
        fds[0] = (struct pollfd){server_fd, POLLIN, 0};
        for (int i = 0; i < MAX_CLIENTS; i++) {
            Client *client = &clients[i];
            short events = client->closing ? 0 : POLLIN;
            if (client->output_len > 0) events |= POLLOUT;
            fds[i + 1] = (struct pollfd){client->fd, events, 0};
        }

        int ready = poll(fds, MAX_CLIENTS + 1, next_timeout());
        if (ready < 0) {
            if (errno == EINTR) continue;
            my_print("Ошибка poll\n");
            status = 1;
            break;
        }
        if (fds[0].revents & POLLIN) accept_client(server_fd);

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd == -1) continue;
            short events = fds[i + 1].revents;
            if (events & (POLLERR | POLLNVAL)) {
                disconnect_client(i);
                continue;
            }
            if ((events & (POLLIN | POLLHUP)) && !clients[i].closing) read_client(i);
            if (clients[i].fd == -1) continue;
            if (events & POLLOUT) write_client(i);
            if ((clients[i].closing && (events & POLLHUP)) ||
                (clients[i].closing && clients[i].output_len == 0))
                disconnect_client(i);
        }
    }

    for (int i = 0; i < MAX_CLIENTS; i++) disconnect_client(i);
    close(server_fd);
    my_print("Сервер остановлен\n");
    return status;
}
