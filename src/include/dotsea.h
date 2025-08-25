#pragma once

#include <stddef.h>
#define MAX_EVENTS 1024
#define MAX_HTTP_REQUEST_SIZE 8192

typedef struct {
    char *method;
    char *url;
    size_t length;
} dotsea_request;

typedef struct {
    int fd;
    int code;
    const char *server;
    char *date_string;
    size_t length;
    const char *type;
    char *data;
} dotsea_response;

typedef void (*dotsea_route)(dotsea_request *request, dotsea_response *response);

dotsea_request dotsea_request_new(const char *request_buffer);
void dotsea_request_free(dotsea_request *self);

dotsea_response dotsea_response_new(int fd);
void dotsea_response_free(dotsea_response *self);

void dotsea_init();
void dotsea_get(const char *url, dotsea_route callback);
void dotsea_post(const char *url, dotsea_route callback);
void dotsea_send(dotsea_response *response);
void dotsea_build_response(dotsea_response *response, int code, const char *type, size_t length, char *data);
void dotsea_run();
