// http.cpp
//
// HTTP with libcurl: the requests to the model and the report webhook.
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#include "http.h"

#include <curl/curl.h>

#include <chrono>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <random>

namespace vscpllm {

namespace {

void
globalInit(void)
{
  static std::once_flag once;
  std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

size_t
collect(char* ptr, size_t size, size_t n, void* user)
{
  auto* out = static_cast<std::string*>(user);
  out->append(ptr, size * n);
  if (out->size() > 8 * 1024 * 1024) {
    return 0; // Enough
  }
  return size * n;
}

struct Curl {
  CURL* h            = nullptr;
  curl_slist* list   = nullptr;
  curl_slist* rcpts  = nullptr;
  Curl()
  {
    globalInit();
    h = curl_easy_init();
    if (nullptr == h) {
      throw HttpError("curl_easy_init failed");
    }
  }
  ~Curl()
  {
    curl_slist_free_all(list);
    curl_slist_free_all(rcpts);
    curl_easy_cleanup(h);
  }
};

} // namespace

HttpResponse
httpSend(const HttpRequest& req)
{
  Curl c;
  HttpResponse resp;
  char err[CURL_ERROR_SIZE] = { 0 };
  curl_easy_setopt(c.h, CURLOPT_URL, req.url.c_str());
  curl_easy_setopt(c.h, CURLOPT_ERRORBUFFER, err);
  curl_easy_setopt(c.h, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c.h, CURLOPT_TIMEOUT, req.timeout);
  curl_easy_setopt(c.h, CURLOPT_CONNECTTIMEOUT, std::min(req.timeout, 15L));
  curl_easy_setopt(c.h, CURLOPT_USERAGENT, "vscpl2drv-llm");
  curl_easy_setopt(c.h, CURLOPT_WRITEFUNCTION, collect);
  curl_easy_setopt(c.h, CURLOPT_WRITEDATA, &resp.body);
  curl_easy_setopt(c.h, CURLOPT_FOLLOWLOCATION, 0L);
  if (!req.tlsVerify) {
    curl_easy_setopt(c.h, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c.h, CURLOPT_SSL_VERIFYHOST, 0L);
  }
  if (!req.user.empty()) {
    curl_easy_setopt(c.h, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
    curl_easy_setopt(c.h, CURLOPT_USERNAME, req.user.c_str());
    curl_easy_setopt(c.h, CURLOPT_PASSWORD, req.password.c_str());
  }
  for (const auto& h : req.headers) {
    c.list = curl_slist_append(c.list, h.c_str());
  }
  // No "Expect: 100-continue" pause for larger bodies
  c.list = curl_slist_append(c.list, "Expect:");
  curl_easy_setopt(c.h, CURLOPT_HTTPHEADER, c.list);
  if ("GET" == req.method) {
    curl_easy_setopt(c.h, CURLOPT_HTTPGET, 1L);
  }
  else {
    curl_easy_setopt(c.h, CURLOPT_POSTFIELDS, req.body.c_str());
    curl_easy_setopt(c.h, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
    if ("POST" != req.method) {
      curl_easy_setopt(c.h, CURLOPT_CUSTOMREQUEST, req.method.c_str());
    }
  }
  const CURLcode rc = curl_easy_perform(c.h);
  if (CURLE_OK != rc) {
    throw HttpError(std::string(*err ? err : curl_easy_strerror(rc)));
  }
  curl_easy_getinfo(c.h, CURLINFO_RESPONSE_CODE, &resp.status);
  return resp;
}

HttpResponse
httpSendOk(const HttpRequest& req, const std::string& what)
{
  HttpResponse resp = httpSend(req);
  if ((resp.status < 200) || (resp.status > 299)) {
    std::string body = resp.body.substr(0, 300);
    for (auto& ch : body) {
      if (('\n' == ch) || ('\r' == ch)) {
        ch = ' ';
      }
    }
    const bool retry = (resp.status >= 500) || (408 == resp.status) || (429 == resp.status);
    throw HttpError(what + ": HTTP " + std::to_string(resp.status) + (body.empty() ? "" : ": " + body), retry);
  }
  return resp;
}

} // namespace vscpllm
