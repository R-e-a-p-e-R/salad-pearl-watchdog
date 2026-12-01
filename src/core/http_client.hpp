#pragma once

#include <string>
#include <utility>
#include <vector>

namespace salad {

struct HttpResponse {
    long status_code = 0;
    std::string body;
    std::string error;

    bool ok() const { return error.empty() && status_code >= 200 && status_code < 300; }
};

/// Performs an HTTP/HTTPS GET request via libcurl.
HttpResponse http_get(const std::string& url,
                      const std::vector<std::pair<std::string, std::string>>& headers = {},
                      long timeout_sec = 15);

/// Performs an HTTP/HTTPS POST request via libcurl.
HttpResponse http_post(const std::string& url,
                       const std::string& body,
                       const std::vector<std::pair<std::string, std::string>>& headers = {},
                       long timeout_sec = 15);

}  // namespace salad
