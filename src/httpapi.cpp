// httpapi.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//

#include "httpapi.h"
#include "driver.h"
#include "webpage.h"

#include <mongoose.h>
#include <spdlog/spdlog.h>

#include <cstring>
#include <stdexcept>

namespace vscpllm {

namespace {

/// Compares without stopping at the first difference
bool
sameSecret(const std::string& a, const std::string& b)
{
  unsigned char diff = static_cast<unsigned char>(a.size() != b.size());
  for (size_t i = 0; i < a.size(); i++) {
    diff |= static_cast<unsigned char>(a[i] ^ ((i < b.size()) ? b[i] : 0));
  }
  return 0 == diff;
}

const char*
statusText(int status)
{
  switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 422: return "Unprocessable Content";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    default: return (status < 400) ? "OK" : "Error";
  }
}

void
sendAnswer(mg_connection* c, int status, const std::string& type, const std::string& body)
{
  const std::string headers = "Content-Type: " + type + "\r\nCache-Control: no-store\r\n";
  mg_printf(c, "HTTP/1.1 %d %s\r\n%sContent-Length: %lu\r\n\r\n", status, statusText(status), headers.c_str(),
            static_cast<unsigned long>(body.size()));
  mg_send(c, body.data(), body.size());
  c->is_draining = 0;
}

} // namespace

HttpApi::HttpApi(const HttpSettings& s, LlmDriver& driver, std::shared_ptr<spdlog::logger> log)
  : m_s(s)
  , m_driver(driver)
  , m_log(std::move(log))
  , m_mgr(std::make_unique<mg_mgr>())
  , m_inbox(std::make_shared<Inbox>())
{
}

HttpApi::~HttpApi()
{
  stop();
}

void
HttpApi::start(void)
{
  if (!m_s.certFile.empty()) {
    m_cert = readTextFile(m_s.certFile);
    m_key  = readTextFile(m_s.keyFile);
  }
  mg_log_set(MG_LL_ERROR);
  mg_mgr_init(m_mgr.get());
  if (!mg_wakeup_init(m_mgr.get())) {
    mg_mgr_free(m_mgr.get());
    throw std::runtime_error("http: mg_wakeup_init failed");
  }
  mg_connection* l = mg_http_listen(m_mgr.get(), m_s.listen.c_str(), handler, this);
  if (nullptr == l) {
    mg_mgr_free(m_mgr.get());
    throw std::runtime_error("http: can not listen on " + m_s.listen + " (is the port taken?)");
  }
  m_port = mg_ntohs(l->loc.port);
  {
    std::lock_guard<std::mutex> lk(m_inbox->mutex);
    m_inbox->mgr = m_mgr.get();
  }
  m_stop   = false;
  m_thread = std::thread(&HttpApi::run, this);
}

void
HttpApi::stop(void)
{
  if (!m_thread.joinable()) {
    return;
  }
  {
    // Answers that come later are thrown away
    std::lock_guard<std::mutex> lk(m_inbox->mutex);
    m_inbox->alive = false;
    m_inbox->mgr   = nullptr;
  }
  m_stop = true;
  m_thread.join();
  mg_mgr_free(m_mgr.get());
}

void
HttpApi::run(void)
{
  while (!m_stop) {
    mg_mgr_poll(m_mgr.get(), 200);
  }
}

void
HttpApi::handler(mg_connection* c, int ev, void* evData)
{
  auto* self = static_cast<HttpApi*>(c->fn_data);
  if ((MG_EV_ACCEPT == ev) && !self->m_cert.empty()) {
    mg_tls_opts opts{};
    opts.cert = mg_str_n(self->m_cert.data(), self->m_cert.size());
    opts.key  = mg_str_n(self->m_key.data(), self->m_key.size());
    mg_tls_init(c, &opts);
  }
  else if (MG_EV_HTTP_MSG == ev) {
    self->onHttp(c, evData);
  }
  else if (MG_EV_WAKEUP == ev) {
    Inbox::Answer a{};
    {
      std::lock_guard<std::mutex> lk(self->m_inbox->mutex);
      const auto it = self->m_inbox->answers.find(c->id);
      if (it == self->m_inbox->answers.end()) {
        return;
      }
      a = std::move(it->second);
      self->m_inbox->answers.erase(it);
      self->m_inbox->open.erase(c->id);
    }
    sendAnswer(c, a.status, a.type, a.body);
  }
  else if (MG_EV_CLOSE == ev) {
    std::lock_guard<std::mutex> lk(self->m_inbox->mutex);
    self->m_inbox->open.erase(c->id);
    self->m_inbox->answers.erase(c->id);
  }
}

void
HttpApi::onHttp(mg_connection* c, void* evData)
{
  auto* hm = static_cast<mg_http_message*>(evData);
  const std::string method(hm->method.buf, hm->method.len);
  const std::string uri(hm->uri.buf, hm->uri.len);

  if (("GET" == method) && (("/" == uri) || ("/index.html" == uri))) {
    if (!m_s.webPage) {
      sendAnswer(c, 404, "text/plain", "Not found\n");
      return;
    }
    sendAnswer(c, 200, "text/html; charset=utf-8", kWebPage);
    return;
  }
  if (0 != uri.rfind("/api/", 0)) {
    sendAnswer(c, 404, "text/plain", "Not found\n");
    return;
  }
  if (!m_s.token.empty()) {
    const mg_str* auth = mg_http_get_header(hm, "Authorization");
    std::string given  = auth ? std::string(auth->buf, auth->len) : "";
    if (0 == given.rfind("Bearer ", 0)) {
      given = given.substr(7);
    }
    if (!sameSecret(given, m_s.token)) {
      sendAnswer(c, 401, "application/json", "{\"error\":\"Log in: Authorization: Bearer <token>\"}");
      return;
    }
  }
  const unsigned long id = c->id;
  {
    std::lock_guard<std::mutex> lk(m_inbox->mutex);
    m_inbox->open.insert(id);
  }
  std::weak_ptr<Inbox> weak = m_inbox;
  m_driver.request(method, uri, std::string(hm->body.buf, hm->body.len),
                   [weak, id](int status, const std::string& type, const std::string& body) {
                     auto inbox = weak.lock();
                     if (!inbox) {
                       return;
                     }
                     std::lock_guard<std::mutex> lk(inbox->mutex);
                     if (!inbox->alive || !inbox->open.count(id) || (nullptr == inbox->mgr)) {
                       return; // The connection is gone, or the server stopped
                     }
                     inbox->answers[id] = Inbox::Answer{ status, type, body };
                     mg_wakeup(inbox->mgr, id, "a", 1);
                   });
}

} // namespace vscpllm
