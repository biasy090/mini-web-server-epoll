#ifndef REQUEST_HANDLER_H
#define REQUEST_HANDLER_H
#include <stddef.h>
#include "http_parser.h"
#include "http_response.h"
#include "user_service.h"
#include "config.h"

int route_dispatch(HttpRequest *req, user_service_t *svc, server_config_t *cfg, http_status_code_t pre_err, HttpResponsePackage *out_pkg);
#endif
