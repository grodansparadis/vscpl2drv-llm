// http.h
//
// HTTP with libcurl: the requests to the model and the report webhook.
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_HTTP_H
#define VSCPL2DRV_LLM_HTTP_H

#include <stdexcept>
#include <string>
#include <vector>

namespace vscpllm {

/// The server could not be reached, or answered with an error
class HttpError : public std::runtime_error {
public:
  explicit HttpError(const std::string& what, bool retry = true)
    : std::runtime_error(what)
    , m_retry(retry)
  {
  }
  bool retry(void) const { return m_retry; }

private:
  bool m_retry;
};

struct HttpRequest {
  std::string method = "POST";
  std::string url;
  std::vector<std::string> headers; ///< "Name: value"
  std::string body;
  std::string user;     ///< Basic authentication when set
  std::string password;
  long timeout   = 30;  ///< Seconds
  bool tlsVerify = true;
};

struct HttpResponse {
  long status = 0;
  std::string body;
};

/// Throws HttpError when the server can not be reached; any HTTP status is
/// returned
HttpResponse
httpSend(const HttpRequest& req);

/// httpSend, and an HttpError for a status that is not 2xx
HttpResponse
httpSendOk(const HttpRequest& req, const std::string& what);

} // namespace vscpllm

#endif
