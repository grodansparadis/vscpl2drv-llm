// vscpl2drv-llm-try.cpp
//
// Try vscpl2drv-llm without a VSCP daemon: opens the driver with a
// configuration, plays events for its sources (measurements that drift, doors
// that open and close), and prints the events the driver sends. Open the
// chat page (http.listen) or use the API while it runs; Ctrl-C stops it.
//
//   vscpl2drv-llm-try <config.json> [options]
//     --url URL         the model server (llm.url)
//     --api API         ollama or openai (llm.api)
//     --model NAME      llm.model
//     --json-mode MODE  schema, object or none (llm.json-mode)
//     --debug           log each event; the API shows the model's answers
//     --listen URL      http.listen
//     --token TOKEN     http.token instead of the configuration's ("" none)
//     --rules FILE      rules.file ("" keeps the rules in memory)
//     --every SECONDS   how often events are played (default 5)
//     --quiet           no events played: only the API
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#include "driver.h"

#include <vscp-class.h>
#include <vscp-type.h>
#include <vscp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <random>
#include <thread>

using namespace vscpllm;

namespace {

std::atomic<bool> g_stop{ false };

void
onSignal(int)
{
  g_stop = true;
}

/// One simulated source
struct Sim {
  const Source* src = nullptr;
  uint16_t vscpClass = 0;
  uint16_t vscpType  = 0;
  uint8_t guid[16]   = { 0 };
  bool measurement   = false;
  double value       = 0;
  double lo = 0, hi = 0;
  double floor = -1e9; ///< The value can not go below (light, humidity)
  uint8_t unit  = 0;
  uint8_t index = 0;
  std::vector<int> stateTypes;
  size_t stateAt = 0;
};

std::vector<uint8_t>
floatMeasurement(float v, uint8_t unit, uint8_t index)
{
  uint32_t bits;
  std::memcpy(&bits, &v, 4);
  return { static_cast<uint8_t>(0xa0 | ((unit & 3) << 3) | (index & 7)), static_cast<uint8_t>(bits >> 24),
           static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8), static_cast<uint8_t>(bits) };
}

std::vector<Sim>
makeSims(const DriverConfig& cfg)
{
  std::vector<Sim> out;
  for (const auto& s : cfg.sources) {
    if (s.events.empty() || (s.events[0].vscpClass < 0) || (s.events[0].vscpType < 0)) {
      continue; // Too vague to make up an event for
    }
    Sim m;
    m.src       = &s;
    m.vscpClass = static_cast<uint16_t>(s.events[0].vscpClass);
    m.vscpType  = static_cast<uint16_t>(s.events[0].vscpType);
    for (int i = 0; i < 16; i++) {
      m.guid[i] = s.guid.guid[i] & s.guid.mask[i];
    }
    if (!s.states.empty()) {
      for (const auto& e : s.events) {
        if (s.states.count(e.vscpType)) {
          m.stateTypes.push_back(e.vscpType);
        }
      }
      if (m.stateTypes.empty()) {
        continue;
      }
      m.vscpType = static_cast<uint16_t>(m.stateTypes.back()); // Closed, off ... first
      out.push_back(m);
      continue;
    }
    if (VSCP_CLASS1_MEASUREMENT != m.vscpClass) {
      continue;
    }
    m.measurement = true;
    m.index       = static_cast<uint8_t>(s.sensorIndex.value_or(0));
    switch (m.vscpType) {
      case VSCP_TYPE_MEASUREMENT_TEMPERATURE: m.unit = 1; m.lo = -5; m.hi = 25; break;
      case VSCP_TYPE_MEASUREMENT_HUMIDITY: m.lo = 30; m.hi = 85; m.floor = 0; break;
      case VSCP_TYPE_MEASUREMENT_ILLUMINANCE: m.lo = 0; m.hi = 800; m.floor = 0; break;
      default: m.lo = 0; m.hi = 100; break;
    }
    if (s.normalMin && s.normalMax) {
      m.lo = *s.normalMin;
      m.hi = *s.normalMax;
    }
    m.value = (m.lo + m.hi) / 2;
    out.push_back(m);
  }
  return out;
}

void
play(LlmDriver& drv, Sim& m, std::mt19937& rng)
{
  std::vector<uint8_t> data;
  if (m.measurement) {
    std::normal_distribution<double> step(0, (m.hi - m.lo) / 30);
    m.value = std::clamp(m.value + step(rng), std::max(m.floor, m.lo - (m.hi - m.lo) / 5), m.hi + (m.hi - m.lo) / 5);
    data    = floatMeasurement(static_cast<float>(m.value), m.unit, m.index);
  }
  else {
    std::uniform_int_distribution<int> chance(0, 5);
    if (0 != chance(rng)) {
      return; // Doors do not move all the time
    }
    m.stateAt  = (m.stateAt + 1) % m.stateTypes.size();
    m.vscpType = static_cast<uint16_t>(m.stateTypes[m.stateAt]);
    data       = { 0, 0, 0 };
  }
  vscpEvent ev;
  std::memset(&ev, 0, sizeof(ev));
  ev.vscp_class = m.vscpClass;
  ev.vscp_type  = m.vscpType;
  std::memcpy(ev.GUID, m.guid, 16);
  ev.sizeData = static_cast<uint16_t>(data.size());
  ev.pdata    = data.data();
  drv.write(&ev);
}

} // namespace

int
main(int argc, char** argv)
{
  if (argc < 2) {
    std::cerr << "Usage: vscpl2drv-llm-try <config.json> [--url URL] [--api ollama|openai] [--model NAME] "
                 "[--json-mode MODE] [--listen URL] [--token TOKEN] [--rules FILE] [--every SECONDS] [--quiet] "
                 "[--debug]\n";
    return 2;
  }
  // --token replaces the configuration's token (and its token file, which
  // may only be readable by the daemon) before the configuration is read
  std::optional<std::string> token;
  for (int i = 2; i + 1 < argc; i++) {
    if (std::string("--token") == argv[i]) {
      token = argv[i + 1];
    }
  }
  DriverConfig cfg;
  try {
    if (token) {
      std::ifstream f(argv[1]);
      if (!f) {
        throw std::runtime_error("can not be read");
      }
      std::stringstream ss;
      ss << f.rdbuf();
      nlohmann::json j = nlohmann::json::parse(ss.str(), nullptr, true, true);
      if (j.contains("http") && j["http"].is_object()) {
        j["http"].erase("token-file");
      }
      j["http"]["token"] = *token;
      cfg = parseConfig(j.dump(), argv[1]);
    }
    else {
      cfg = loadConfig(argv[1]);
    }
  }
  catch (const std::exception& e) {
    std::cerr << argv[1] << ": " << e.what() << "\n";
    return 1;
  }
  int every  = 5;
  bool quiet = false;
  bool rulesGiven = false;
  for (int i = 2; i < argc; i++) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::cerr << a << " needs a value\n";
        std::exit(2);
      }
      return argv[++i];
    };
    if ("--url" == a) {
      cfg.llm.url = next();
    }
    else if ("--api" == a) {
      cfg.llm.api = next();
    }
    else if ("--token" == a) {
      next(); // Used above
    }
    else if ("--debug" == a) {
      cfg.debug = true;
    }
    else if ("--json-mode" == a) {
      cfg.llm.jsonMode = next();
    }
    else if ("--model" == a) {
      cfg.llm.model = next();
    }
    else if ("--listen" == a) {
      cfg.http.listen = next();
      cfg.http.enable = true;
    }
    else if ("--rules" == a) {
      cfg.rules.file = next();
      rulesGiven     = true;
    }
    else if ("--every" == a) {
      every = std::max(1, std::atoi(next().c_str()));
    }
    else if ("--quiet" == a) {
      quiet = true;
    }
    else {
      std::cerr << "Unknown option " << a << "\n";
      return 2;
    }
  }
  if (!rulesGiven && (0 == cfg.rules.file.rfind("/var/lib/vscp", 0))) {
    cfg.rules.file = "vscpl2drv-llm-try-rules.json"; // Not the daemon's rules
  }

  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);
  LlmDriver drv;
  try {
    drv.open(cfg, "FF:FF:FF:FF:FF:FF:FF:F5:0A:00:00:00:00:00:00:00");
  }
  catch (const std::exception& e) {
    std::cerr << "The driver did not open: " << e.what() << "\n";
    return 1;
  }
  if (cfg.http.enable) {
    std::cout << "Chat page and API: " << cfg.http.listen.substr(0, cfg.http.listen.rfind(':') + 1) << drv.httpPort()
              << "/\n";
  }
  std::vector<Sim> sims = makeSims(drv.config());
  if (!quiet) {
    std::cout << "Playing events for " << sims.size() << " sources every " << every << " s\n";
  }
  std::mt19937 rng(std::random_device{}());
  auto nextPlay = std::chrono::steady_clock::now();
  while (!g_stop) {
    if (!quiet && (std::chrono::steady_clock::now() >= nextPlay)) {
      for (auto& m : sims) {
        play(drv, m, rng);
      }
      nextPlay = std::chrono::steady_clock::now() + std::chrono::seconds(every);
    }
    vscpEvent ev;
    if (drv.read(&ev, 200)) {
      std::string data;
      char hex[8];
      for (uint16_t i = 0; i < ev.sizeData; i++) {
        std::snprintf(hex, sizeof(hex), "%s%u", i ? "," : "", ev.pdata[i]);
        data += hex;
      }
      std::cout << "=> event to the daemon: " << classToken(ev.vscp_class) << ":" << typeToken(ev.vscp_class, ev.vscp_type)
                << " data " << data << "\n";
      delete[] ev.pdata;
    }
  }
  drv.close();
  return 0;
}
