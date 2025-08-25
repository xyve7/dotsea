#include <arpa/inet.h>
#include <asm-generic/errno-base.h>
#include <asm-generic/errno.h>
#include <asm-generic/socket.h>
#include <dotsea.h>
#include <errno.h>
#include <fcntl.h>
#include <hashmap.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/sendfile.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

hashmap get_routes;
hashmap post_routes;

dotsea_request dotsea_request_new(const char *request_buffer) {
    // We keep track of the delim and current string
    const char *current = request_buffer;
    const char *delim_after = strchr(current, ' ');
    if (!delim_after) {
        fprintf(stderr, "dotsea_request_new: Malformed HTTP Request\n");
        exit(EXIT_FAILURE);
    }
    char *method = strndup(current, delim_after - current);

    current = delim_after + 1;
    delim_after = strchr(current, ' ');
    if (!delim_after) {
        fprintf(stderr, "dotsea_request_new: Malformed HTTP Request\n");
        exit(EXIT_FAILURE);
    }
    char *url = strndup(current, delim_after - current);

    size_t length = 0;
    while (true) {
        delim_after = strchr(current, '\n');
        if (!delim_after) {
            break;
        }
        current = delim_after + 1;

        if (strncmp(current, "Content-Length", 14) == 0) {
            const char *colon = strchr(current, ':');
            if (!colon) {
                fprintf(stderr, "dotsea_request_new: Malformed HTTP Request\n");
                exit(EXIT_FAILURE);
            }
            colon++;

            length = strtoul(colon, nullptr, 10);
            break;
        }
    }

    return (dotsea_request){
        .method = method,
        .url = url,
        .length = length
    };
}

void dotsea_request_free(dotsea_request *self) {
    free(self->method);
    free(self->url);
}

dotsea_response dotsea_response_new(int fd) {
    dotsea_response response = {
        .fd = fd,
        .server = "http/1.0",
    };
    return response;
}
void dotsea_response_free(dotsea_response *self) {
    free(self->data);
}

void dotsea_init() {
    get_routes = hashmap_new();
    post_routes = hashmap_new();
}

void dotsea_send(dotsea_response *response) {
    char *response_buffer = nullptr;
    int bytes = asprintf(&response_buffer, "HTTP/1.1 %d OK\r\n"
                                           "Server: %s\r\n"
                                           "Date: %s\r\n"
                                           "Content-Type: %s\r\n"
                                           "Content-Length: %zu\r\n"
                                           "\r\n"
                                           "%s",
                         response->code, response->server, response->date_string, response->type, response->length, response->data);
    send(response->fd, response_buffer, bytes, 0);
    free(response_buffer);
}
void dotsea_build_response(dotsea_response *response, int code, const char *type, size_t length, char *data) {
    response->code = code;
    response->length = length;
    response->data = strndup(data, length);
    response->type = type;
    response->data = strdup(data);
}
void dotsea_get(const char *url, dotsea_route callback) {
    hashmap_set(&get_routes, url, callback, sizeof(callback));
}
void dotsea_post(const char *url, dotsea_route callback) {
    hashmap_set(&post_routes, url, callback, sizeof(callback));
}
void dotsea_run() {
    // We hint to what connection we want
    struct addrinfo hints;
    memset(&hints, 0, sizeof(struct addrinfo));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    // This is done to make sure everything works on both IPv4 and IPv6
    struct addrinfo *response;
    int gai_error;
    if ((gai_error = getaddrinfo(nullptr, "4390", &hints, &response) != 0)) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(gai_error));
        return;
    }

    // Create a socket
    int server_fd = socket(response->ai_family, response->ai_socktype, response->ai_protocol);
    if (server_fd == -1) {
        fprintf(stderr, "socket: %s\n", strerror(errno));
        return;
    }

    // Shut off the port in use
    int yes = 1;
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) == -1) {
        fprintf(stderr, "setsockopt: %s\n", strerror(errno));
        return;
    }

    // Bind to the port
    if (bind(server_fd, response->ai_addr, response->ai_addrlen) == -1) {
        fprintf(stderr, "bind: %s\n", strerror(errno));
        return;
    }

    // We listen
    if (listen(server_fd, 10) == -1) {
        fprintf(stderr, "listen: %s\n", strerror(errno));
        return;
    }

    // We don't connect, since this is a client

    // The glorious epoll
    // We create a file descriptor to track our watched file descriptors
    int epoll_fd = epoll_create1(0);
    if (epoll_fd == -1) {
        fprintf(stderr, "epoll_create1: %s\n", strerror(errno));
        return;
    }

    // We create a server event so we know when there is an incomming connection
    struct epoll_event server_event = {
        .events = EPOLLIN,
        .data.fd = server_fd
    };
    if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, server_fd, &server_event) == -1) {
        fprintf(stderr, "epoll_ctl: %s\n", strerror(errno));
        return;
    }

    // Our list of events
    struct epoll_event events[MAX_EVENTS];
    int fd_count;
    // Our main event loop
    while (true) {
        // We wait and get the polled stuff
        fd_count = epoll_wait(epoll_fd, events, MAX_EVENTS, -1);
        if (fd_count == -1) {
            fprintf(stderr, "epoll_wait: %s\n", strerror(errno));
            return;
        }
        // We accept a connection
        struct sockaddr_storage client_addr;
        socklen_t client_addrlen = sizeof(client_addr);

        // Go through every fd
        for (int i = 0; i < fd_count; i++) {
            // If its the server fd, that means we have a new connection
            if (events[i].data.fd == server_fd) {
                // We accept it
                int client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &client_addrlen);
                if (client_fd == -1) {
                    fprintf(stderr, "accept: %s\n", strerror(errno));
                    return;
                }
                // Make it non blocking
                fcntl(client_fd, F_SETFL, O_NONBLOCK);

                // We add it to the epoll watch
                struct epoll_event client_event = {
                    .events = EPOLLIN | EPOLLET,
                    .data.fd = client_fd
                };
                if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, client_fd, &client_event) == -1) {
                    fprintf(stderr, "epoll_ctl: %s\n", strerror(errno));
                    return;
                }
            } else if (events[i].events & EPOLLIN) {
                // We handle any other req
                int client_fd = events[i].data.fd;
                char request_buffer[MAX_HTTP_REQUEST_SIZE] = {0};
                while (1) {
                    // Read the data
                    ssize_t n = recv(client_fd, request_buffer, sizeof(request_buffer), 0);
                    if (n > 0) {
                        dotsea_request request = dotsea_request_new(request_buffer);
                        dotsea_response response = dotsea_response_new(client_fd);

                        // Get the route for the specific request
                        hashmap_object *route_entry;
                        if (strcmp(request.method, "GET") == 0) {
                            route_entry = hashmap_get(&get_routes, request.url);
                        } else if (strcmp(request.method, "POST") == 0) {
                            route_entry = hashmap_get(&post_routes, request.url);
                        } else {
                            fprintf(stderr, "Unsupported method: %s\n", request.method);
                            return;
                        }

                        // If there is no route entry, that means we need to return a 404
                        if (route_entry) {
                            dotsea_route call = route_entry->value;
                            call(&request, &response);
                        } else {
                            dotsea_build_response(&response, 404, "text/html", 20, "<p>404 Not Found</p>");
                        }
                        fprintf(stderr, "%s: %s %d\n", request.method, request.url, response.code);
                        dotsea_send(&response);

                        dotsea_request_free(&request);
                    } else if (n == 0 || errno == ECONNRESET) {
                        // The peer disconnects, so just close it
                        close(client_fd);
                        break;
                    } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        // We have more data, come back later
                        break;
                    } else {
                        // Some other error
                        fprintf(stderr, "recv: %s\n", strerror(errno));
                        break;
                    }
                }
            }
        }
    }

    freeaddrinfo(response);
    close(server_fd);
}
