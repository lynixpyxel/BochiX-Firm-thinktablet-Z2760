#ifndef BOCHIX_NET_H
#define BOCHIX_NET_H

#include <stddef.h>

/* Perform synchronous HTTP or HTTPS request (call only from worker threads).
 * Returns HTTP status code (e.g. 200) on success, or negative error code on transport failure. */
int bochix_http_req(const char *method, const char *url,
                    const char *bearer_token, const char *json_body,
                    char **resp_body_out, size_t *resp_len_out,
                    int timeout_sec);

#endif /* BOCHIX_NET_H */
