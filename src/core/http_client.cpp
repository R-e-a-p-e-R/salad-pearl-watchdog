#include "core/http_client.hpp"

#include <curl/curl.h>
#include <mutex>

namespace salad {

namespace {

void ensure_curl_init() {
    static std::once_flag flag;
    std::call_once(flag, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

size_t write_callback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* buf = static_cast<std::string*>(userdata);
    const size_t total = size * nmemb;
    buf->append(ptr, total);
    return total;
}

HttpResponse perform_request(const std::string& url,
                             const std::string* post_body,
                             const std::vector<std::pair<std::string, std::string>>& headers,
                             long timeout_sec) {
    ensure_curl_init();
    HttpResponse resp;

    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "curl_easy_init failed";
        return resp;
    }

    struct curl_slist* header_list = nullptr;
    for (const auto& [k, v] : headers) {
        std::string h = k + ": " + v;
        header_list = curl_slist_append(header_list, h.c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_sec);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "salad-pearl-watchdog/1.0");

    if (header_list) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
    }

    if (post_body != nullptr) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_body->data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(post_body->size()));
    }

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        resp.error = curl_easy_strerror(res);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.status_code);
    }

    if (header_list) {
        curl_slist_free_all(header_list);
    }
    curl_easy_cleanup(curl);
    return resp;
}

}  // namespace

HttpResponse http_get(const std::string& url,
                      const std::vector<std::pair<std::string, std::string>>& headers,
                      long timeout_sec) {
    return perform_request(url, nullptr, headers, timeout_sec);
}

HttpResponse http_post(const std::string& url,
                       const std::string& body,
                       const std::vector<std::pair<std::string, std::string>>& headers,
                       long timeout_sec) {
    return perform_request(url, &body, headers, timeout_sec);
}

}  // namespace salad
