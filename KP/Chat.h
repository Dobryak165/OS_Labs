#ifndef CHAT_H
#define CHAT_H

#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define MAX_LOGIN 32
#define MAX_TEXT 512
#define MAX_LINE 600
#define MAX_DELAY 604800

void my_print(const char *str) {
    size_t bytes_left = strlen(str);
    while (bytes_left > 0) {
        ssize_t bytes = write(1, str, bytes_left);
        if (bytes < 0 && errno == EINTR) continue;
        if (bytes <= 0) return;
        str += bytes;
        bytes_left -= (size_t)bytes;
    }
}

int read_number(const char *str, int min, int max, int *result) {
    char *endptr;
    errno = 0;
    long value = strtol(str, &endptr, 10);
    if (errno == ERANGE || endptr == str || *endptr != '\0' || value < min || value > max) return 0;
    *result = (int)value;
    return 1;
}

int valid_login(const char *str) {
    size_t len = strlen(str);
    if (len == 0 || len > MAX_LOGIN) return 0;
    for (size_t i = 0; i < len; i++) {
        char c = str[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && c != '_' && c != '-') return 0;
    }
    return 1;
}

char *next_word(char **rest) {
    char *word = *rest;
    while (*word == ' ' || *word == '\t') word++;
    char *end = word;
    while (*end && *end != ' ' && *end != '\t') end++;
    if (*end) *end++ = '\0';
    *rest = end;
    return word;
}

char *skip_spaces(char *str) {
    while (*str == ' ' || *str == '\t') str++;
    return str;
}

#endif
