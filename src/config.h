// config.h
//
// The configuration of vscpl2drv-llm (a JSON file, see docs/configure.md).
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_CONFIG_H
#define VSCPL2DRV_LLM_CONFIG_H

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace vscpllm {

/// A mistake in the configuration (or in a rule): the text says what is wrong
class ConfigError : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

struct ClassType {
  int vscpClass = -1; ///< -1: any
  int vscpType  = -1; ///< -1: any
  bool matches(uint16_t c, uint16_t t) const
  {
    return ((vscpClass < 0) || (vscpClass == c)) && ((vscpType < 0) || (vscpType == t));
  }
};

/// "VSCP_CLASS1_MEASUREMENT:VSCP_TYPE_MEASUREMENT_TEMPERATURE", "10:6",
/// "VSCP_CLASS1_MEASUREMENT" (any type)
ClassType
parseClassType(const std::string& text);

/// The number of a class or type token, -1 when there is none
int
lookupToken(const std::string& name, bool isClass);

/// "VSCP_CLASS1_MEASUREMENT", or the number as text
std::string
classToken(uint16_t vscpClass);

/// "VSCP_TYPE_MEASUREMENT_TEMPERATURE", or the number as text. Level I
/// classes that also exist as Level II (CLASS2.LEVEL1, 512 + class) are
/// looked up as the Level I class.
std::string
typeToken(uint16_t vscpClass, uint16_t vscpType);

/// The short name of a type: VSCP_TYPE_INFORMATION_OPENED -> "opened"
std::string
typeWord(uint16_t vscpClass, uint16_t vscpType);

struct GuidPattern {
  uint8_t guid[16] = { 0 };
  uint8_t mask[16] = { 0 }; ///< 0xff: the byte must match
  bool any(void) const;     ///< All bytes "*"
  bool matches(const uint8_t* g) const
  {
    for (int i = 0; i < 16; i++) {
      if ((g[i] & mask[i]) != (guid[i] & mask[i])) {
        return false;
      }
    }
    return true;
  }
};

/// "FF:FF:...:01"; "*" for a byte that may be anything; "" or "*": any GUID
GuidPattern
parseGuidPattern(const std::string& text);

std::string
guidToString(const uint8_t* guid);

/// HH:MM -> minutes after midnight; throws ConfigError
int
parseTimeOfDay(const std::string& text, const std::string& what);

std::string
timeOfDayText(int minutes);

struct LogSettings {
  bool consoleEnable         = true;
  std::string consoleLevel   = "info";
  std::string consolePattern = "[vscpl2drv-llm %c] [%^%l%$] %v";
  bool fileEnable            = false;
  std::string fileLevel      = "info";
  std::string filePattern    = "[vscpl2drv-llm %c] [%^%l%$] %v";
  std::string filePath       = "/var/log/vscp/vscpl2drv-llm.log";
  uint64_t fileMaxSize       = 5 * 1024 * 1024;
  uint32_t fileMaxFiles      = 7;
};

/// The language model: a local server with the Ollama API or the OpenAI
/// chat completions API (llama.cpp's llama-server, LM Studio, vLLM,
/// LocalAI, ...)
struct LlmSettings {
  std::string api   = "ollama"; ///< "ollama" or "openai"
  std::string url   = "http://127.0.0.1:11434";
  std::string model = "qwen2.5:3b";
  std::string apiKey;           ///< Bearer token (api-key-file), most local servers need none
  long timeout        = 180;    ///< Seconds for one answer
  double temperature  = 0.1;
  int maxTokens       = 800;
  int contextSize     = 8192;   ///< Ollama num_ctx; 0 the model's default
  std::string jsonMode = "schema"; ///< "schema", "object" (any JSON) or "none"
  bool tlsVerify       = true;
  std::string keepAlive;        ///< Ollama keep_alive ("30m"), empty: the server's default
};

struct HttpSettings {
  bool enable         = true;
  std::string listen  = "http://127.0.0.1:8095";
  std::string token;            ///< Bearer token (token-file); empty: no login
  bool webPage        = true;   ///< The chat page at /
  std::string certFile;         ///< https: PEM certificate and key
  std::string keyFile;
};

/// A named thing the assistant knows: "garage temperature", "front door"
struct Source {
  std::string name;
  std::string description;
  std::vector<ClassType> events;     ///< Empty: all
  GuidPattern guid;
  std::optional<int> sensorIndex;
  std::optional<int> zone;
  std::optional<int> subzone;
  std::map<int, std::string> states; ///< Type -> word ("open", "closed"); else the type's own word
  std::string unit;                  ///< Unit text instead of the event's
  int decimals = -1;                 ///< -1: as it comes
  std::optional<double> normalMin;   ///< Reports: a value outside is unusual
  std::optional<double> normalMax;
  uint32_t expectEvery = 0;          ///< Reports: no event for this many seconds is unusual
};

struct ActionParam {
  std::string name;
  std::string description;
  size_t byte   = 0;   ///< Data byte the value goes to
  double min    = 0;
  double max    = 255;
  double scale  = 1;   ///< The byte is round(value * scale)
  std::optional<double> defaultValue;
};

/// An event the assistant (and the rules) may send
struct Action {
  std::string name;
  std::string description;
  uint16_t vscpClass = 0;
  uint16_t vscpType  = 0;
  bool hasGuid       = false; ///< Else the driver's GUID
  uint8_t guid[16]   = { 0 };
  std::vector<uint8_t> data;
  std::vector<ActionParam> params;
  bool confirm     = false;   ///< Asked from the assistant: wait for a confirmation
  uint8_t priority = 3;
};

struct CommandSettings {
  bool enable          = true;
  bool confirm         = false; ///< Every command waits for a confirmation
  uint32_t maxActions  = 5;     ///< Per question
  uint32_t confirmTime = 300;   ///< Seconds a command waits for its confirmation
};

struct RuleSettings {
  bool enable        = true;
  std::string file;            ///< Where rules are kept; empty: only in memory
  bool autoEnable    = false;  ///< A rule made from text runs at once (else after enable)
  size_t maxRules    = 200;
  uint32_t defaultCooldown = 60;
};

struct ReportSettings {
  bool enable       = false;
  uint32_t interval = 0;       ///< Seconds between reports, 0: only "at"
  std::vector<int> at;         ///< Minutes after midnight (local time)
  uint32_t window   = 86400;   ///< Seconds of history a report looks at
  bool useLlm       = true;    ///< Else only the local findings
  std::string webhookUrl;      ///< POST the report here
  std::vector<std::string> webhookHeaders;
  std::string webhookFormat = "json"; ///< "json" or "text" (ntfy, Home Assistant ...)
  bool alarmEvent   = false;   ///< CLASS1.ALARM when something is unusual
  uint8_t alarmIndex = 0;
  uint8_t alarmZone  = 0;
  uint8_t alarmSubzone = 0;
  size_t keep       = 50;      ///< Reports kept for /api/reports
  std::string instructions;    ///< Extra text for the report prompt
};

struct DriverConfig {
  bool debug = false;
  LogSettings logging;
  LlmSettings llm;
  HttpSettings http;
  std::string site;            ///< A description of the place, for the model
  std::string language = "English";
  std::string instructions;    ///< Extra text for the assistant's prompt
  std::map<std::string, std::string> nodes; ///< GUID (text) -> name
  std::vector<Source> sources;
  std::vector<Action> actions;
  CommandSettings commands;
  RuleSettings rules;
  ReportSettings reports;
  bool unnamedSources    = true;   ///< Also tell the model about events of no source
  size_t maxUnnamed      = 100;
  size_t historySize     = 20000;  ///< Readings kept (all sources)
  uint32_t historyAge    = 2 * 86400;
  size_t queueSize       = 10000;  ///< Events waiting to be looked at
  uint32_t statsInterval = 3600;   ///< Seconds between statistics in the log, 0 never
  std::string path;                ///< The file it came from
};

DriverConfig
loadConfig(const std::string& path);

DriverConfig
parseConfig(const std::string& jsonText, const std::string& path = "");

/// A file next to the configuration file when relative
std::string
resolvePath(const std::string& file, const std::string& configPath);

std::string
readTextFile(const std::string& path);

} // namespace vscpllm

#endif
