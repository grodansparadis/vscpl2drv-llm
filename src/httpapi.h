// httpapi.h
//
// The HTTP API (and the chat page at /) with mongoose, on its own thread.
// Requests go to LlmDriver::request; an answer that takes long (the model)
// comes back from another thread and is sent with mg_wakeup.
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_HTTPAPI_H
#define VSCPL2DRV_LLM_HTTPAPI_H

#include "config.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>

struct mg_connection;
struct mg_mgr;

namespace spdlog {
class logger;
}

namespace vscpllm {

class LlmDriver;

class HttpApi {
public:
  HttpApi(const HttpSettings& s, LlmDriver& driver, std::shared_ptr<spdlog::logger> log);
  ~HttpApi();

  /// Listens; throws std::runtime_error when it can not
  void start(void);
  void stop(void);

  /// The port it listens on (also when "listen" says :0)
  uint16_t port(void) const { return m_port; }

  /// Answers that wait to be sent (shared with the threads that make them)
  struct Inbox {
    std::mutex mutex;
    bool alive     = true;
    mg_mgr* mgr    = nullptr;
    std::set<unsigned long> open; ///< Connections that wait for an answer
    struct Answer {
      int status;
      std::string type;
      std::string body;
    };
    std::map<unsigned long, Answer> answers;
  };

private:
  static void handler(mg_connection* c, int ev, void* evData);
  void onHttp(mg_connection* c, void* evData);
  void run(void);

  HttpSettings m_s;
  LlmDriver& m_driver;
  std::shared_ptr<spdlog::logger> m_log;
  std::unique_ptr<mg_mgr> m_mgr;
  std::shared_ptr<Inbox> m_inbox;
  std::thread m_thread;
  std::atomic<bool> m_stop{ false };
  std::atomic<uint16_t> m_port{ 0 };
  std::string m_cert, m_key;
};

} // namespace vscpllm

#endif
