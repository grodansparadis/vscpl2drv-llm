// llm.h
//
// The language model: a chat request to a local server with the Ollama API
// (/api/chat) or the OpenAI chat completions API (/v1/chat/completions:
// llama.cpp's llama-server, LM Studio, vLLM, LocalAI, Jan ...).
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_LLM_H
#define VSCPL2DRV_LLM_LLM_H

#include "config.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace vscpllm {

/// The model could not be reached or gave no usable answer
class LlmError : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

struct ChatMessage {
  std::string role; ///< "system", "user", "assistant"
  std::string content;
};

/// The first JSON object in a text (also inside ```json fences); throws LlmError
nlohmann::json
extractJson(const std::string& text);

class LlmClient {
public:
  explicit LlmClient(const LlmSettings& s);
  virtual ~LlmClient() = default;

  /// The answer of the model. schema: the JSON schema the answer must
  /// follow (json-mode "schema"), nullptr for free text. Ordered: the
  /// servers make the model write the properties in the schema's order.
  virtual std::string chat(const std::vector<ChatMessage>& messages, const nlohmann::ordered_json* schema);

  /// chat() and the JSON object in the answer
  nlohmann::json chatJson(const std::vector<ChatMessage>& messages, const nlohmann::ordered_json& schema);

  /// The models the server has (to check it is there)
  std::vector<std::string> models(void);

  uint64_t requests(void) const { return m_requests; }
  uint64_t failures(void) const { return m_failures; }
  double lastSeconds(void) const { return m_lastSeconds; }

private:
  LlmSettings m_s;
  std::atomic<uint64_t> m_requests{ 0 };
  std::atomic<uint64_t> m_failures{ 0 };
  std::atomic<double> m_lastSeconds{ 0 };
};

} // namespace vscpllm

#endif
