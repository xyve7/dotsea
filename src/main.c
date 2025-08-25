#include <dotsea.h>

void sample(dotsea_request *request, dotsea_response *response) {
    (void)request;
    dotsea_build_response(response, 200, "text/plain", 13, "Hello, World!");
}

int main() {
    dotsea_init();
    dotsea_get("/", sample);
    dotsea_run();
}
