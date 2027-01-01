// driver.h
//
// One instance of vscpl2drv-llm. Events from the daemon update the state and
// run the rules (event thread); questions, commands and reports use the model
// (worker thread); the HTTP API (its own thread) takes the questions. Events
// for the daemon (actions) wait in a queue for VSCPRead.
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_DRIVER_H
#define VSCPL2DRV_LLM_DRIVER_H

#include "actions.h"
#include "assistant.h"
#include "config.h"
#include "event.h"
#include "llm.h"
#include "reports.h"
#include "rules.h"
#include "state.h"

#include <vscp.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace spdlog {
class logger;
}

namespace vscpllm {

class HttpApi;

/// The answer to an API request: status, content type, body
using Reply = std::function<void(int status, const std::string& type, const std::string& body)>;

class LlmDriver {
public:
  struct Statistics {
    std::atomic<uint64_t> received{ 0 };
    std::atomic<uint64_t> dropped{ 0 };   ///< Events not looked at: the queue was full
    std::atomic<uint64_t> questions{ 0 };
    std::atomic<uint64_t> sent{ 0 };      ///< Events to the daemon
    std::atomic<uint64_t> rulesFired{ 0 };
    std::atomic<uint64_t> reports{ 0 };
    std::atomic<uint64_t> llmErrors{ 0 };
  };

  LlmDriver();
  ~LlmDriver();

  /// guid: the driver's GUID (from the daemon)
  void open(const std::string& configPath, const std::string& guid);
  void open(const DriverConfig& cfg, const std::string& guid);
  void close(void);

  /// An event from the daemon (copied, never blocks)
  void write(const vscpEvent* pev);

  /// An event for the daemon; false after timeoutMs without one.
  /// pev->pdata is allocated with new[] (the daemon frees it)
  bool read(vscpEvent* pev, uint32_t timeoutMs);

  /// An API request (from HttpApi, or the tests). reply may be called on
  /// another thread, later (questions to the model).
  void request(const std::string& method, const std::string& path, const std::string& body, const Reply& reply);

  /// Wait until queued events and jobs are done (tests)
  bool waitIdle(uint32_t timeoutMs);

  /// A report now, on this thread (tests)
  Report reportNow(void);

  const Statistics& stats(void) const { return m_stats; }
  const DriverConfig& config(void) const { return m_cfg; }
  uint16_t httpPort(void) const;

private:
  void eventLoop(void);
  void workerLoop(void);
  bool submit(std::function<void()> job); ///< false: too many waiting
  void send(const OutEvent& ev);
  void publish(const Report& r);
  void fire(const std::vector<Rules::Firing>& firings);
  void logStats(void);
  nlohmann::json status(void) const;

  DriverConfig m_cfg;
  std::shared_ptr<spdlog::logger> m_log;
  uint8_t m_guid[16] = { 0 };
  std::unique_ptr<State> m_state;
  std::unique_ptr<Rules> m_rules;
  std::unique_ptr<LlmClient> m_llm;
  std::unique_ptr<Assistant> m_assistant;
  std::unique_ptr<HttpApi> m_http;

  std::mutex m_mutex; ///< m_in, m_out, m_stop, m_busy
  std::condition_variable m_cvIn;
  std::condition_variable m_cvOut;
  std::deque<EventInfo> m_in;
  std::deque<vscpEvent> m_out; ///< pdata owned (new[])
  bool m_stop = false;
  bool m_open = false;
  size_t m_busy = 0;

  std::mutex m_jobMutex;
  std::condition_variable m_cvJob;
  std::deque<std::function<void()>> m_jobs;
  size_t m_working = 0;

  std::mutex m_reportMutex;
  std::deque<Report> m_reports; ///< Newest last
  time_t m_lastReport = 0;
  time_t m_nextReport = 0;
  bool m_reportQueued = false;

  std::thread m_eventThread;
  std::thread m_workerThread;
  std::chrono::steady_clock::time_point m_lastStats;
  time_t m_started = 0;
  Statistics m_stats;
};

} // namespace vscpllm

#endif
