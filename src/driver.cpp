// driver.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
//
// The MIT License (MIT)
//
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//

#include "driver.h"
#include "http.h"
#include "httpapi.h"

#include <vscp-class.h>
#include <vscp-type.h>

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstring>
#include <ctime>

using namespace std::chrono;
using json = nlohmann::json;

namespace vscpllm {

namespace {

constexpr size_t kOutQueue = 1000; ///< Events waiting for the daemon
constexpr size_t kJobQueue = 16;   ///< Questions and reports waiting for the model

std::shared_ptr<spdlog::logger>
makeLogger(const LogSettings& ls)
{
  std::vector<spdlog::sink_ptr> sinks;
  if (ls.consoleEnable) {
    auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    console->set_level(spdlog::level::from_str(ls.consoleLevel));
    console->set_pattern(ls.consolePattern);
    sinks.push_back(console);
  }
  if (ls.fileEnable) {
    try {
      auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(ls.filePath, ls.fileMaxSize, ls.fileMaxFiles);
      file->set_level(spdlog::level::from_str(ls.fileLevel));
      file->set_pattern(ls.filePattern);
      sinks.push_back(file);
    }
    catch (const spdlog::spdlog_ex& e) {
      std::fprintf(stderr, "[vscpl2drv-llm] Can not open the log file %s: %s\n", ls.filePath.c_str(), e.what());
    }
  }
  // Not registered: each driver instance has its own logger
  auto logger = std::make_shared<spdlog::logger>("vscpl2drv-llm", sinks.begin(), sinks.end());
  logger->set_level(spdlog::level::trace); // The sinks decide
  logger->flush_on(spdlog::level::info);
  return logger;
}

json
parseBody(const std::string& body)
{
  if (body.empty()) {
    return json::object();
  }
  json j = json::parse(body, nullptr, false);
  if (j.is_discarded() || !j.is_object()) {
    throw ConfigError("The request body must be a JSON object");
  }
  return j;
}

void
replyJson(const Reply& reply, int status, const json& j)
{
  reply(status, "application/json", j.dump());
}

void
replyError(const Reply& reply, int status, const std::string& msg)
{
  replyJson(reply, status, { { "error", msg } });
}

/// "/api/rules/r3/enable" -> { "api", "rules", "r3", "enable" }
std::vector<std::string>
splitPath(const std::string& path)
{
  std::vector<std::string> out;
  std::string part;
  const std::string p = path.substr(0, path.find('?'));
  for (const char c : p) {
    if ('/' == c) {
      if (!part.empty()) {
        out.push_back(part);
      }
      part.clear();
    }
    else {
      part += c;
    }
  }
  if (!part.empty()) {
    out.push_back(part);
  }
  return out;
}

} // namespace

LlmDriver::LlmDriver() = default;

LlmDriver::~LlmDriver()
{
  close();
}

void
LlmDriver::open(const std::string& configPath, const std::string& guid)
{
  open(loadConfig(configPath), guid);
}

void
LlmDriver::open(const DriverConfig& cfg, const std::string& guid)
{
  if (m_open) {
    throw std::runtime_error("The driver is already open");
  }
  m_cfg = cfg;
  LogSettings ls = cfg.logging;
  if (cfg.debug) { // Debug lines are only seen at debug level
    for (auto* level : { &ls.consoleLevel, &ls.fileLevel }) {
      if (spdlog::level::from_str(*level) > spdlog::level::debug) {
        *level = "debug";
      }
    }
  }
  m_log = makeLogger(ls);
  std::memset(m_guid, 0, sizeof(m_guid));
  if (!guid.empty() && ("-" != guid)) {
    const GuidPattern g = parseGuidPattern(guid);
    std::memcpy(m_guid, g.guid, 16);
  }
  m_state = std::make_unique<State>(m_cfg);
  m_rules = std::make_unique<Rules>(m_cfg);
  m_rules->load();
  m_llm       = std::make_unique<LlmClient>(m_cfg.llm);
  m_assistant = std::make_unique<Assistant>(
    m_cfg, *m_state, *m_rules, *m_llm, [this](const OutEvent& ev) { send(ev); }, m_guid);
  m_started    = std::time(nullptr);
  m_lastStats  = steady_clock::now();
  m_nextReport = m_cfg.reports.enable ? nextReport(m_cfg.reports, m_started, 0) : 0;
  m_stop       = false;
  if (m_cfg.http.enable) {
    m_http = std::make_unique<HttpApi>(m_cfg.http, *this, m_log);
    m_http->start(); // Throws when the address is taken
  }
  m_eventThread  = std::thread(&LlmDriver::eventLoop, this);
  m_workerThread = std::thread(&LlmDriver::workerLoop, this);
  m_open         = true;

  size_t enabled = 0;
  for (const auto& r : m_rules->list()) {
    enabled += r.enabled ? 1 : 0;
  }
  m_log->info("Started: model {} at {} ({}), {} sources, {} actions, {} rules ({} enabled){}{}", m_cfg.llm.model,
              m_cfg.llm.url, m_cfg.llm.api, m_cfg.sources.size(), m_cfg.actions.size(), m_rules->list().size(), enabled,
              m_http ? ", API at " + m_cfg.http.listen : std::string(),
              m_cfg.reports.enable ? ", reports on" : "");
  // Is the model there? Only a warning: it may start later than the daemon
  submit([this] {
    try {
      const auto list = m_llm->models();
      const bool found =
        list.empty() || std::any_of(list.begin(), list.end(), [&](const std::string& m) {
          return (m == m_cfg.llm.model) || (0 == m.rfind(m_cfg.llm.model + ":", 0)) ||
                 (0 == m_cfg.llm.model.rfind(m + ":", 0));
        });
      if (!found) {
        std::string names;
        for (const auto& m : list) {
          names += (names.empty() ? "" : ", ") + m;
        }
        m_log->warn("The model server has no model '{}' (it has: {})", m_cfg.llm.model, names);
      }
    }
    catch (const LlmError& e) {
      m_log->warn("The model server is not reachable yet: {}", e.what());
    }
  });
}

void
LlmDriver::close(void)
{
  if (!m_open) {
    return;
  }
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_stop = true;
  }
  m_cvIn.notify_all();
  m_cvOut.notify_all();
  m_cvJob.notify_all();
  if (m_http) {
    m_http->stop();
  }
  if (m_eventThread.joinable()) {
    m_eventThread.join();
  }
  if (m_workerThread.joinable()) {
    m_workerThread.join();
  }
  m_http.reset();
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    for (auto& ev : m_out) {
      delete[] ev.pdata;
    }
    m_out.clear();
    m_in.clear();
  }
  try {
    m_rules->save(); // The firing counters
  }
  catch (const std::exception& e) {
    m_log->warn("{}", e.what());
  }
  logStats();
  m_log->info("Stopped");
  m_log->flush();
  m_open = false;
}

uint16_t
LlmDriver::httpPort(void) const
{
  return m_http ? m_http->port() : 0;
}

void
LlmDriver::write(const vscpEvent* pev)
{
  // Our own events come back from the daemon: they are not news
  if (0 == std::memcmp(pev->GUID, m_guid, 16)) {
    return;
  }
  EventInfo e = eventInfo(pev);
  m_stats.received++;
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (m_in.size() >= m_cfg.queueSize) {
      m_stats.dropped++;
      return;
    }
    m_in.push_back(std::move(e));
  }
  m_cvIn.notify_one();
}

bool
LlmDriver::read(vscpEvent* pev, uint32_t timeoutMs)
{
  std::unique_lock<std::mutex> lk(m_mutex);
  m_cvOut.wait_for(lk, milliseconds(timeoutMs), [this] { return m_stop || !m_out.empty(); });
  if (m_out.empty()) {
    return false;
  }
  *pev = m_out.front(); // pdata goes to the caller
  m_out.pop_front();
  return true;
}

void
LlmDriver::send(const OutEvent& oe)
{
  vscpEvent ev;
  std::memset(&ev, 0, sizeof(ev));
  ev.head         = static_cast<uint16_t>((oe.priority & 7) << 5) | VSCP_HEADER16_FRAME_VERSION_UNIX_NS;
  ev.year         = 0xffff;
  ev.month        = 0xff;
  ev.timestamp_ns = static_cast<uint64_t>(duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count());
  ev.vscp_class   = oe.vscpClass;
  ev.vscp_type    = oe.vscpType;
  std::memcpy(ev.GUID, oe.guid, 16);
  ev.sizeData = static_cast<uint16_t>(oe.data.size());
  ev.pdata    = nullptr;
  if (ev.sizeData) {
    ev.pdata = new uint8_t[ev.sizeData];
    std::memcpy(ev.pdata, oe.data.data(), ev.sizeData);
  }
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (m_out.size() >= kOutQueue) {
      delete[] m_out.front().pdata;
      m_out.pop_front();
      m_log->warn("Events are not read by the daemon: dropped the oldest");
    }
    m_out.push_back(ev);
  }
  m_stats.sent++;
  m_log->info("Sent {} ({}:{})", oe.action, classToken(oe.vscpClass), typeToken(oe.vscpClass, oe.vscpType));
  m_cvOut.notify_one();
}

void
LlmDriver::fire(const std::vector<Rules::Firing>& firings)
{
  for (const auto& f : firings) {
    std::vector<std::string> done, errors;
    m_assistant->run(f.then, "rule " + f.id, done, errors);
    m_stats.rulesFired++;
    m_log->info("Rule {} '{}' fired", f.id, f.rule);
    for (const auto& e : errors) {
      m_log->error("Rule {} '{}': {}", f.id, f.rule, e);
    }
  }
}

void
LlmDriver::eventLoop(void)
{
  for (;;) {
    std::deque<EventInfo> batch;
    {
      std::unique_lock<std::mutex> lk(m_mutex);
      m_cvIn.wait_for(lk, milliseconds(500), [this] { return m_stop || !m_in.empty(); });
      if (m_stop) {
        return;
      }
      batch.swap(m_in);
      m_busy = batch.size();
    }
    const time_t now = std::time(nullptr);
    for (const auto& e : batch) {
      const auto changes = m_state->update(e, now);
      if (m_cfg.debug) {
        // Which source took the event: to find the events of your nodes
        std::string what = "no source";
        for (const auto& c : changes) {
          what = (c.named ? "'" : "unnamed '") + c.name + "' " +
                 (c.measurement ? valueText(c.value, "", -1) : c.state);
        }
        m_log->debug("Event {}:{} from {} -> {}", classToken(e.vscpClass), typeToken(e.vscpClass, e.vscpType),
                     e.guidText, what);
      }
      if (m_cfg.rules.enable && !changes.empty()) {
        fire(m_rules->onChanges(changes, *m_state, now));
      }
    }
    if (m_cfg.rules.enable) {
      fire(m_rules->onTick(*m_state, now));
    }
    // A report when it is due (made on the worker thread: it asks the model)
    if (m_nextReport && (now >= m_nextReport)) {
      bool queue = false;
      {
        std::lock_guard<std::mutex> lk(m_reportMutex);
        queue          = !m_reportQueued;
        m_reportQueued = true;
        m_nextReport   = nextReport(m_cfg.reports, now, now);
      }
      if (queue && !submit([this] {
            publish(reportNow());
            std::lock_guard<std::mutex> lk(m_reportMutex);
            m_reportQueued = false;
          })) {
        std::lock_guard<std::mutex> lk(m_reportMutex);
        m_reportQueued = false;
        m_log->warn("A report was left out: the model is busy");
      }
    }
    if (m_cfg.statsInterval && (steady_clock::now() - m_lastStats > seconds(m_cfg.statsInterval))) {
      m_lastStats = steady_clock::now();
      logStats();
    }
    {
      std::lock_guard<std::mutex> lk(m_mutex);
      m_busy = 0;
    }
  }
}

bool
LlmDriver::submit(std::function<void()> job)
{
  {
    std::lock_guard<std::mutex> lk(m_jobMutex);
    if (m_jobs.size() >= kJobQueue) {
      return false;
    }
    m_jobs.push_back(std::move(job));
  }
  m_cvJob.notify_one();
  return true;
}

void
LlmDriver::workerLoop(void)
{
  for (;;) {
    std::function<void()> job;
    {
      std::unique_lock<std::mutex> lk(m_jobMutex);
      m_cvJob.wait_for(lk, milliseconds(500), [this] {
        std::lock_guard<std::mutex> lk2(m_mutex);
        return m_stop || !m_jobs.empty();
      });
      {
        std::lock_guard<std::mutex> lk2(m_mutex);
        if (m_stop) {
          return;
        }
      }
      if (m_jobs.empty()) {
        continue;
      }
      job = std::move(m_jobs.front());
      m_jobs.pop_front();
      m_working = 1;
    }
    try {
      job();
    }
    catch (const std::exception& e) {
      m_log->error("{}", e.what());
    }
    std::lock_guard<std::mutex> lk(m_jobMutex);
    m_working = 0;
  }
}

Report
LlmDriver::reportNow(void)
{
  Report r = makeReport(m_cfg, *m_state, m_cfg.reports.useLlm ? m_llm.get() : nullptr, std::time(nullptr));
  if (!r.error.empty()) {
    m_stats.llmErrors++;
  }
  return r;
}

void
LlmDriver::publish(const Report& r)
{
  m_stats.reports++;
  m_log->info("Report{}: {}", r.unusual ? " (unusual)" : "", r.toText());
  if (!r.error.empty()) {
    m_log->warn("The report was made without the model: {}", r.error);
  }
  {
    std::lock_guard<std::mutex> lk(m_reportMutex);
    m_reports.push_back(r);
    while (m_reports.size() > std::max<size_t>(1, m_cfg.reports.keep)) {
      m_reports.pop_front();
    }
    m_lastReport = r.time;
  }
  if (!m_cfg.reports.webhookUrl.empty()) {
    HttpRequest req;
    req.url     = m_cfg.reports.webhookUrl;
    req.headers = m_cfg.reports.webhookHeaders;
    if ("text" == m_cfg.reports.webhookFormat) {
      req.headers.push_back("Content-Type: text/plain; charset=utf-8");
      req.body = r.toText();
    }
    else {
      req.headers.push_back("Content-Type: application/json");
      req.body = r.toJson().dump();
    }
    try {
      httpSendOk(req, "The report webhook");
    }
    catch (const HttpError& e) {
      m_log->error("{}", e.what());
    }
  }
  if (m_cfg.reports.alarmEvent && r.unusual) {
    OutEvent ev;
    ev.vscpClass = VSCP_CLASS1_ALARM;
    ev.vscpType  = VSCP_TYPE_ALARM_ALARM;
    std::memcpy(ev.guid, m_guid, 16);
    ev.data     = { m_cfg.reports.alarmIndex, m_cfg.reports.alarmZone, m_cfg.reports.alarmSubzone };
    ev.priority = 2;
    ev.action   = "report alarm";
    send(ev);
  }
}

bool
LlmDriver::waitIdle(uint32_t timeoutMs)
{
  const auto end = steady_clock::now() + milliseconds(timeoutMs);
  while (steady_clock::now() < end) {
    bool idle = false;
    {
      std::lock_guard<std::mutex> lk(m_mutex);
      std::lock_guard<std::mutex> lk2(m_jobMutex);
      idle = m_in.empty() && (0 == m_busy) && m_jobs.empty() && (0 == m_working);
    }
    if (idle) {
      return true;
    }
    std::this_thread::sleep_for(milliseconds(10));
  }
  return false;
}

void
LlmDriver::logStats(void)
{
  m_log->info("Statistics: {} events received ({} dropped), {} questions, {} events sent, {} rules fired, {} reports, "
              "{} model requests ({} failed, last {:.1f} s)",
              m_stats.received.load(), m_stats.dropped.load(), m_stats.questions.load(), m_stats.sent.load(),
              m_stats.rulesFired.load(), m_stats.reports.load(), m_llm->requests(), m_llm->failures(),
              m_llm->lastSeconds());
}

json
LlmDriver::status(void) const
{
  size_t enabled  = 0;
  const auto list = m_rules->list();
  for (const auto& r : list) {
    enabled += r.enabled ? 1 : 0;
  }
  json j = { { "model", m_cfg.llm.model },
             { "api", m_cfg.llm.api },
             { "url", m_cfg.llm.url },
             { "started", static_cast<int64_t>(m_started) },
             { "sources", m_state->size() },
             { "actions", m_cfg.actions.size() },
             { "rules", list.size() },
             { "rules-enabled", enabled },
             { "commands", m_cfg.commands.enable },
             { "rules-allowed", m_cfg.rules.enable },
             { "reports", m_cfg.reports.enable },
             { "received", m_stats.received.load() },
             { "dropped", m_stats.dropped.load() },
             { "questions", m_stats.questions.load() },
             { "sent", m_stats.sent.load() },
             { "rules-fired", m_stats.rulesFired.load() },
             { "report-count", m_stats.reports.load() },
             { "llm-requests", m_llm->requests() },
             { "llm-failures", m_llm->failures() },
             { "llm-last-seconds", m_llm->lastSeconds() } };
  if (m_nextReport) {
    j["next-report"] = static_cast<int64_t>(m_nextReport);
  }
  return j;
}

void
LlmDriver::request(const std::string& method, const std::string& path, const std::string& body, const Reply& reply)
{
  const auto p = splitPath(path);
  if ((p.size() < 2) || ("api" != p[0])) {
    replyError(reply, 404, "Not found");
    return;
  }
  const std::string& what = p[1];
  try {
    if (("GET" == method) && ("status" == what)) {
      replyJson(reply, 200, status());
    }
    else if (("GET" == method) && ("state" == what)) {
      replyJson(reply, 200, m_state->toJson(std::time(nullptr)));
    }
    else if (("GET" == method) && ("actions" == what)) {
      replyJson(reply, 200, actionsJson(m_cfg.actions));
    }
    else if (("GET" == method) && ("prompt" == what)) {
      reply(200, "text/plain; charset=utf-8", m_assistant->systemPrompt(std::time(nullptr)));
    }
    else if (("POST" == method) && ("ask" == what)) {
      const json j = parseBody(body);
      const std::string text    = j.value("text", "");
      const std::string session = j.value("session", "");
      if (text.empty() || (text.size() > 4000)) {
        replyError(reply, 400, "\"text\" must be 1..4000 characters");
        return;
      }
      m_stats.questions++;
      if (!submit([this, text, session, reply] {
            try {
              const AskResult r = m_assistant->ask(text, session);
              m_log->info("Asked: '{}' -> '{}'{}", text, r.reply, r.done.empty() ? "" : " (did " + std::to_string(r.done.size()) + ")");
              replyJson(reply, 200, r.toJson(m_cfg.debug));
            }
            catch (const LlmError& e) {
              m_stats.llmErrors++;
              m_log->error("{}", e.what());
              replyError(reply, 502, e.what());
            }
          })) {
        replyError(reply, 503, "The model is busy, try again");
      }
    }
    else if (("POST" == method) && (("confirm" == what) || ("cancel" == what)) && (3 == p.size())) {
      if ("cancel" == what) {
        replyJson(reply, m_assistant->cancel(p[2]) ? 200 : 404, { { "cancelled", p[2] } });
        return;
      }
      std::vector<std::string> done, errors;
      if (!m_assistant->confirm(p[2], done, errors)) {
        replyError(reply, 404, "No command " + p[2] + " waits (it may have expired)");
        return;
      }
      replyJson(reply, 200, { { "done", done }, { "errors", errors } });
    }
    else if (("POST" == method) && ("run" == what)) {
      if (!m_cfg.commands.enable) {
        replyError(reply, 403, "Commands are turned off (commands.enable)");
        return;
      }
      const ActionCall c = parseCall(parseBody(body));
      std::vector<std::string> done, errors;
      m_assistant->run({ c }, "api", done, errors);
      replyJson(reply, errors.empty() ? 200 : 400, { { "done", done }, { "errors", errors } });
    }
    else if ("rules" == what) {
      if (("GET" == method) && (2 == p.size())) {
        json list = json::array();
        for (const auto& r : m_rules->list()) {
          json rj           = Rules::toJson(r);
          rj["description"] = Rules::describe(r);
          list.push_back(rj);
        }
        replyJson(reply, 200, list);
      }
      else if (("POST" == method) && (2 == p.size())) {
        if (!m_cfg.rules.enable) {
          replyError(reply, 403, "Rules are turned off (rules.enable)");
          return;
        }
        const json j = parseBody(body);
        if (j.contains("rule")) { // A rule as JSON: no model needed
          Rule r = m_rules->parse(j["rule"], *m_state);
          r.id.clear();
          if (!j["rule"].contains("enabled")) {
            r.enabled = m_cfg.rules.autoEnable;
          }
          const std::string id = m_rules->add(r);
          json rj              = Rules::toJson(*m_rules->get(id));
          rj["description"]    = Rules::describe(*m_rules->get(id));
          replyJson(reply, 201, rj);
          return;
        }
        const std::string text = j.value("text", "");
        if (text.empty() || (text.size() > 4000)) {
          replyError(reply, 400, "Give \"text\" (the rule in words) or \"rule\" (JSON)");
          return;
        }
        if (!submit([this, text, reply] {
              try {
                const AskResult r = m_assistant->ask(text, "", true);
                replyJson(reply, r.rule.is_null() ? 422 : 201, r.toJson(m_cfg.debug));
              }
              catch (const LlmError& e) {
                m_stats.llmErrors++;
                replyError(reply, 502, e.what());
              }
            })) {
          replyError(reply, 503, "The model is busy, try again");
        }
      }
      else if (("DELETE" == method) && (3 == p.size())) {
        replyJson(reply, m_rules->remove(p[2]) ? 200 : 404, { { "removed", p[2] } });
      }
      else if (("POST" == method) && (4 == p.size()) && (("enable" == p[3]) || ("disable" == p[3]))) {
        if (!m_rules->enable(p[2], "enable" == p[3])) {
          replyError(reply, 404, "No rule " + p[2]);
          return;
        }
        json rj           = Rules::toJson(*m_rules->get(p[2]));
        rj["description"] = Rules::describe(*m_rules->get(p[2]));
        m_log->info("Rule {} '{}' {}", p[2], rj.value("name", ""), ("enable" == p[3]) ? "enabled" : "disabled");
        replyJson(reply, 200, rj);
      }
      else {
        replyError(reply, 404, "Not found");
      }
    }
    else if ("reports" == what) {
      if (("GET" == method) && (2 == p.size())) {
        json list = json::array();
        std::lock_guard<std::mutex> lk(m_reportMutex);
        for (auto it = m_reports.rbegin(); it != m_reports.rend(); ++it) {
          list.push_back(it->toJson());
        }
        replyJson(reply, 200, list);
      }
      else if (("POST" == method) && (3 == p.size()) && ("run" == p[2])) {
        if (!submit([this, reply] {
              const Report r = reportNow();
              publish(r);
              replyJson(reply, 200, r.toJson());
            })) {
          replyError(reply, 503, "The model is busy, try again");
        }
      }
      else {
        replyError(reply, 404, "Not found");
      }
    }
    else {
      replyError(reply, 404, "Not found");
    }
  }
  catch (const ConfigError& e) {
    replyError(reply, 400, e.what());
  }
  catch (const json::exception& e) {
    replyError(reply, 400, e.what());
  }
}

} // namespace vscpllm
