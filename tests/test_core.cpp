// test_core.cpp
//
// The parts without a model: the configuration, the state, the actions, the
// rules (checking, firing, time windows, the rules file), the reports'
// findings and schedule, and reading JSON out of a model's answer.
//
//   test_core <path to examples/home/vscpl2drv-llm.json>
//

#include "actions.h"
#include "config.h"
#include "event.h"
#include "llm.h"
#include "reports.h"
#include "rules.h"
#include "state.h"
#include "testutil.h"

#include <vscp-class.h>
#include <vscp-type.h>

#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>

using namespace vscpllm;
using testutil::check;
using json = nlohmann::json;

namespace {

/// Local time: 2026-12-28 (a Monday) at hh:mm
time_t
at(int hh, int mm, int day = 28)
{
  struct tm t {};
  t.tm_year  = 2026 - 1900;
  t.tm_mon   = 11;
  t.tm_mday  = day;
  t.tm_hour  = hh;
  t.tm_min   = mm;
  t.tm_isdst = -1;
  return std::mktime(&t);
}

EventInfo
temperature(uint8_t node, float value, uint8_t sensor = 0)
{
  testutil::TestEvent e(VSCP_CLASS1_MEASUREMENT, VSCP_TYPE_MEASUREMENT_TEMPERATURE,
                        testutil::measurementFloat(value, 1, sensor), node);
  for (int i = 0; i < 8; i++) {
    e.ev.GUID[i] = (7 == i) ? 0xfe : 0xff;
  }
  return eventInfo(e.get());
}

EventInfo
measurement(uint16_t type, uint8_t node, float value, uint8_t unit, uint8_t sensor)
{
  testutil::TestEvent e(VSCP_CLASS1_MEASUREMENT, type, testutil::measurementFloat(value, unit, sensor), node);
  e.ev.GUID[7] = 0xfe;
  return eventInfo(e.get());
}

EventInfo
door(bool open)
{
  testutil::TestEvent e(VSCP_CLASS1_INFORMATION, open ? VSCP_TYPE_INFORMATION_OPENED : VSCP_TYPE_INFORMATION_CLOSED,
                        { 0, 0, 0 }, 0x10);
  e.ev.GUID[7] = 0xfe;
  return eventInfo(e.get());
}

bool
throwsConfig(const std::function<void()>& f, const std::string& part = "")
{
  try {
    f();
  }
  catch (const ConfigError& e) {
    if (!part.empty() && (std::string(e.what()).find(part) == std::string::npos)) {
      std::fprintf(stderr, "  (message was: %s)\n", e.what());
      return false;
    }
    return true;
  }
  return false;
}

void
testConfig(const DriverConfig& cfg)
{
  check(cfg.sources.size() == 6, "six sources in the example");
  check(cfg.actions.size() == 7, "seven actions in the example");
  check(cfg.reports.enable && (cfg.reports.at.size() == 2) && (cfg.reports.at[0] == 7 * 60), "report times");
  check(cfg.site.find("garage") != std::string::npos, "site as lines");
  const Action* dim = findAction(cfg.actions, "living room lights");
  check(dim && (dim->params.size() == 1) && (dim->params[0].max == 100), "action parameter");
  check(cfg.sources[5].states.at(VSCP_TYPE_INFORMATION_OPENED) == "open", "state words");

  check(typeToken(10, 6) == "VSCP_TYPE_MEASUREMENT_TEMPERATURE", "type token");
  check(typeWord(1060, 6) == "temperature", "Level II measurement types are the measurement types");
  check(typeWord(20, 7) == "opened", "type word");
  check(typeWord(512 + 30, 5) == "turnon", "CLASS2.LEVEL1 types");

  auto bad = [](const std::string& text, const std::string& part) {
    check(throwsConfig([&] { parseConfig(text); }, part), "config error: " + part);
  };
  bad("{\"sources\": [{\"name\": \"x\", \"event\": \"VSCP_CLASS1_MEASURE:6\"}]}", "not a class token");
  bad("{\"sources\": [{\"name\": \"x\"}, {\"name\": \"X\"}]}", "Two sources");
  bad("{\"actions\": [{\"name\": \"a\"}]}", "needs 'event'");
  bad("{\"actions\": [{\"name\": \"a\", \"event\": \"VSCP_CLASS1_CONTROL\"}]}", "class and a type");
  bad("{\"actions\": [{\"name\": \"a\", \"event\": \"30:5\", \"params\": [{\"name\": \"p\", \"max\": 300}]}]}", "bytes");
  bad("{\"actions\": [{\"name\": \"a\", \"event\": \"30:5\", \"guid\": \"FF:*:00:00:00:00:00:00:00:00:00:00:00:00:00:00\"}]}",
      "* bytes");
  bad("{\"http\": {\"listen\": \"https://0.0.0.0:8443\"}}", "cert-file");
  bad("{\"llm\": {\"api\": \"gpt\"}}", "\"ollama\" or \"openai\"");
  bad("{\"reports\": {\"enable\": true}}", "interval");
  bad("{\"reports\": {\"enable\": true, \"at\": [\"25:00\"]}}", "time of day");
  bad("{\"logging\": {\"console-level\": \"loud\"}}", "log level");
  bad("not json", "Not valid JSON");
  check(parseConfig("{} // comments are allowed").llm.api == "ollama", "defaults");
}

void
testState(const DriverConfig& cfg)
{
  State st(cfg);
  const time_t now = at(12, 0);
  auto ch = st.update(temperature(1, 21.46f), now);
  check((ch.size() == 1) && (ch[0].name == "living room temperature") && ch[0].measurement, "named measurement");
  check(!ch[0].hadValue, "first reading has no value before");
  ch = st.update(temperature(1, 22.0f), now + 60);
  check(ch[0].hadValue && testutil::approx(ch[0].before, 21.46, 1e-4), "value before");
  const auto s = st.find("Living Room Temperature");
  check(s && (s->unit == "°C") && testutil::approx(s->value, 22.0), "find by name, unit");
  const std::string table = st.table(now + 120);
  check(table.find("- living room temperature: 22.0 °C (60 s ago)") != std::string::npos, "table: " + table);
  check(table.find("garage temperature: no event yet") != std::string::npos, "sources without events are listed");
  check(table.find("(its states: open closed)") != std::string::npos, "state words in the table");

  ch = st.update(door(true), now);
  check((ch.size() == 1) && (ch[0].state == "open") && ch[0].stateBefore.empty(), "state from the source's words");
  ch = st.update(door(false), now + 1);
  check((ch[0].state == "closed") && (ch[0].stateBefore == "open"), "state before");

  // Not a source of the configuration: an unnamed one
  ch = st.update(temperature(0x99, 5.0f), now);
  check((ch.size() == 1) && !ch[0].named && (ch[0].name.find("temperature (sensor 0) of FF:FF") == 0), "unnamed: " + ch[0].name);
  ch = st.update(measurement(VSCP_TYPE_MEASUREMENT_HUMIDITY, 1, 64, 0, 1), now);
  check((ch.size() == 1) && (ch[0].name == "bathroom humidity"), "sensor index picks the source");

  const auto stats = st.stats(now + 120, 3600);
  bool found = false;
  for (const auto& x : stats) {
    if (x.name == "living room temperature") {
      found = (x.readings == 2) && testutil::approx(x.min, 21.46, 1e-4) && testutil::approx(x.max, 22.0) &&
              testutil::approx(x.mean, 21.73, 1e-4);
    }
  }
  check(found, "statistics");
  check(st.resolve("garage") && (st.resolve("garage")->name == "garage temperature"), "short name");
  check(!st.resolve("temperature"), "a short name that fits two sources is not used");
  check(!st.resolve("attic"), "no such source");
}

void
testActions(const DriverConfig& cfg)
{
  uint8_t guid[16];
  std::memset(guid, 0xaa, 16);
  OutEvent ev = buildEvent(cfg.actions, ActionCall{ "Hall Light On", {} }, guid);
  check((ev.vscpClass == VSCP_CLASS1_CONTROL) && (ev.vscpType == VSCP_TYPE_CONTROL_TURNON), "action event");
  check((ev.data == std::vector<uint8_t>{ 0, 1, 1 }) && (0xaa == ev.guid[0]), "action data and the driver's GUID");
  ev = buildEvent(cfg.actions, ActionCall{ "living room lights", { { "level", 30 } } }, guid);
  check(ev.data == std::vector<uint8_t>{ 30, 1, 3 }, "parameter into its byte");
  check(throwsConfig([&] { buildEvent(cfg.actions, ActionCall{ "living room lights", { { "level", 150 } } }, guid); }, "0..100"),
        "parameter out of range");
  check(throwsConfig([&] { buildEvent(cfg.actions, ActionCall{ "living room lights", {} }, guid); }, "needs the parameter"),
        "missing parameter");
  check(throwsConfig([&] { buildEvent(cfg.actions, ActionCall{ "hall light on", { { "x", 1 } } }, guid); }, "no parameter"),
        "unknown parameter");
  check(throwsConfig([&] { buildEvent(cfg.actions, ActionCall{ "open the garage door", {} }, guid); }, "no action"),
        "unknown action");
  {
    DriverConfig scaled = parseConfig(R"({"actions": [{"name": "vent", "event": "30:5", "data": [0, 4, 1],
        "params": [{"name": "opening", "byte": 0, "max": 100, "scale": 2.55}]}]})");
    check(buildEvent(scaled.actions, ActionCall{ "vent", { { "opening", 50 } } }, guid).data[0] == 128, "scale rounds as on paper");
    check(buildEvent(scaled.actions, ActionCall{ "vent", { { "opening", 100 } } }, guid).data[0] == 255, "scale: the top");
  }
  {
    // One choice per action, with only its own parameters
    const auto sch = actionCallSchema(cfg.actions);
    check(sch.contains("anyOf") && (sch["anyOf"].size() == 2), "action schema: plain actions and one with parameters");
    check(sch["anyOf"][0]["properties"]["name"]["enum"].size() == 6, "the six actions without parameters together");
    const auto& dim = sch["anyOf"][1];
    check((dim["properties"]["name"]["enum"][0] == "living room lights") &&
            (dim["properties"]["params"]["properties"]["level"]["maximum"] == 100) &&
            (dim["properties"]["params"]["additionalProperties"] == false) &&
            (dim["properties"]["params"]["required"][0] == "level"),
          "the parameters of one action: " + dim.dump());
  }
  const ActionCall c = parseCall(json::parse(R"({"name": "living room lights", "params": {"level": "45"}})"));
  check((c.params.at("level") == 45) && (callText(c) == "living room lights (level 45)"), "call from JSON");
}

void
testRules(DriverConfig cfg, const std::string& folder)
{
  cfg.rules.file = folder + "/rules.json";
  State st(cfg);
  Rules rules(cfg);
  auto parse = [&](const char* text) { return rules.parse(json::parse(text), st); };

  // Checking
  check(throwsConfig([&] { parse(R"({"when": {"source": "attic"}, "then": ["hall light on"]})"); }, "no source 'attic'"),
        "unknown source");
  check(throwsConfig([&] { parse(R"({"when": {"source": "front door"}, "then": ["sing"]})"); }, "no action 'sing'"),
        "unknown action");
  check(throwsConfig([&] { parse(R"({"when": {"source": "front door", "state": "ajar"}, "then": ["hall light on"]})"); },
                     "has no state 'ajar'"),
        "state that is not one of the source's words");
  check(throwsConfig([&] { parse(R"({"at": "22:00", "when": {"source": "front door"}, "then": ["hall light on"]})"); },
                     "not both"),
        "when and at");
  check(throwsConfig([&] { parse(R"({"then": ["hall light on"]})"); }, "needs \"when\""), "no trigger");
  check(throwsConfig([&] { parse(R"({"when": {"source": "front door", "state": "open", "above": 22}, "then": ["hall light on"]})"); },
                     "has states (open, closed), not values"),
        "above on a source with states");
  check(throwsConfig([&] { parse(R"({"when": {"source": "garage temperature", "above": 2, "below": 9}, "then": ["hall light on"]})"); },
                     "only one of"),
        "two tests");
  check(parse(R"({"at": "23:30", "days": ["night"], "then": ["porch light off"]})").days == 0x7f, "a time of day as a day");
  {
    // The schema only has names that exist
    const std::string schema = ruleSchema(cfg).dump();
    check((schema.find(R"("enum":["front door"])") != std::string::npos) &&
            (schema.find(R"("enum":["open","closed"])") != std::string::npos ||
             schema.find(R"("enum":["closed","open"])") != std::string::npos) &&
            (schema.find(R"("garage temperature")") != std::string::npos) && (schema.find("\"porch light off\"") != std::string::npos),
          "rule schema from the configuration: " + schema.substr(0, 300));
  }
  check(throwsConfig([&] { parse(R"({"when": {"source": "front door"}, "days": ["someday"], "then": ["hall light on"]})"); },
                     "not a day"),
        "bad day");
  st.update(temperature(0x99, 5.0f), at(12, 0));
  check(throwsConfig([&] { parse(R"({"when": {"source": "temperature (sensor 0) of FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:99"}, "then": ["hall light on"]})"); },
                     "named sources"),
        "rules use named sources only");

  // A door rule in the evening, on weekdays
  Rule r = parse(R"({"name": "door", "when": {"source": "front door", "state": "open"},
                     "after": "22:00", "before": "06:00", "days": ["weekdays"], "cooldown": 300,
                     "then": [{"name": "hall light on"}]})");
  check((r.after == 22 * 60) && (r.before == 6 * 60) && (r.days == 0x3e), "time window and days");
  r.enabled = true;
  const std::string id = rules.add(r);
  check("r1" == id, "first id");

  auto fired = [&](const EventInfo& e, time_t t) {
    const auto ch = st.update(e, t);
    return rules.onChanges(ch, st, t).size();
  };
  check(0 == fired(door(true), at(21, 0)), "before the window");
  check(0 == fired(door(false), at(21, 1)), "closing does not fire");
  check(1 == fired(door(true), at(23, 0)), "fires in the window");
  check(0 == fired(door(true), at(23, 1)), "open again: no change, no firing");
  check(0 == fired(door(false), at(23, 2)) && (0 == fired(door(true), at(23, 3))), "cooldown");
  check(0 == fired(door(false), at(23, 10)), "close");
  check(1 == fired(door(true), at(2, 0, 29)), "after midnight: the window of Monday night");
  // 2027-01-03 is a Sunday (day 34 of December)
  check(0 == fired(door(false), at(23, 20, 34)) + fired(door(true), at(23, 30, 34)), "not on Sunday");

  // A frost guard: fires when the value goes below, once
  Rule frost = parse(R"({"when": {"source": "garage", "below": 3}, "cooldown": 0, "then": ["garage heater on"]})");
  check(frost.when.source == "garage temperature", "short source name in a rule");
  frost.enabled = true;
  rules.add(frost);
  check(0 == fired(temperature(2, 5.0f), at(12, 0)), "above the limit");
  check(1 == fired(temperature(2, 2.5f), at(12, 1)), "goes below");
  check(0 == fired(temperature(2, 2.0f), at(12, 2)), "stays below");
  check(0 == fired(temperature(2, 4.0f), at(12, 3)) && (1 == fired(temperature(2, 1.0f), at(12, 4))), "goes below again");

  // Every day at 23:30, only when it is dark
  st.update(measurement(VSCP_TYPE_MEASUREMENT_ILLUMINANCE, 3, 500, 0, 0), at(23, 0));
  Rule night = parse(R"({"at": "23:30", "only-if": [{"source": "outdoor light", "below": 50}], "then": ["porch light off"]})");
  night.enabled = true;
  rules.add(night);
  check(rules.onTick(st, at(23, 30)).empty(), "only-if: it is not dark");
  st.update(measurement(VSCP_TYPE_MEASUREMENT_ILLUMINANCE, 3, 10, 0, 0), at(23, 30));
  check(rules.onTick(st, at(23, 31)).empty(), "not at 23:31");
  check(1 == rules.onTick(st, at(23, 30, 29)).size(), "at 23:30 when dark");
  check(rules.onTick(st, at(23, 30, 29) + 20).empty(), "once a minute");

  // Disabled rules do nothing; the file keeps them
  check(rules.enable("r1", false) && !rules.get("r1")->enabled, "disable");
  check(0 == fired(door(false), at(23, 0, 35)) + fired(door(true), at(23, 20, 35)), "a disabled rule does not fire");
  check(Rules::describe(*rules.get("r1")) == "When front door is open, after 22:00, before 06:00, on mon tue wed thu fri: hall light on",
        "describe: " + Rules::describe(*rules.get("r1")));
  Rules again(cfg);
  again.load();
  const auto list = again.list();
  check((list.size() == 3) && (list[0].id == "r1") && !list[0].enabled && (list[2].at == 23 * 60 + 30), "rules file");
  Rule next = parse(R"({"when": {"source": "front door"}, "then": ["hall light off"]})");
  check("r4" == again.add(next), "ids go on after the loaded ones");
  check(again.remove("r4") && !again.remove("r4"), "remove");
}

void
testReports(const DriverConfig& cfg)
{
  State st(cfg);
  const time_t now = at(12, 0);
  st.update(temperature(1, 21.0f), now - 3000);
  st.update(temperature(1, 27.5f), now - 2000); // Above normal 26
  st.update(temperature(2, 1.0f), now - 1000);  // Below normal 2, and silent since (expect-every 900)
  st.update(door(true), now - 500);
  st.update(door(false), now - 400);
  const Report r = makeReport(cfg, st, nullptr, now);
  auto has = [&](const std::string& part) {
    for (const auto& f : r.findings) {
      if (f.find(part) != std::string::npos) {
        return true;
      }
    }
    return false;
  };
  check(has("living room temperature was up to 27.5 °C, above its normal 26.0 °C"), "above normal");
  check(has("garage temperature was down to 1.0 °C, below its normal 2.0 °C"), "below normal");
  check(has("No event from garage temperature for 17 min"), "silent source");
  check(r.unusual && r.error.empty() && !r.summary.empty(), "report without a model");
  check(r.statistics.find("front door: closed 1 time, open 1 time") != std::string::npos, "state counts: " + r.statistics);
  check(r.statistics.find("bathroom humidity: no events at all") != std::string::npos, "no events");

  ReportSettings rs;
  rs.interval = 3600;
  check(nextReport(rs, now, 0) == now + 3600, "interval");
  check(nextReport(rs, now, now - 1000) == now + 2600, "interval from the last");
  rs.interval = 0;
  rs.at       = { 7 * 60, 19 * 60 };
  check(nextReport(rs, at(12, 0), 0) == at(19, 0), "at: later today");
  check(nextReport(rs, at(19, 0), 0) == at(7, 0, 29), "at: tomorrow");
}

void
testJson(void)
{
  check(extractJson("{\"a\": 1}")["a"] == 1, "plain");
  check(extractJson("Sure! ```json\n{\"reply\": \"x } y\", \"n\": {\"m\": 2}}\n``` Hope it helps")["n"]["m"] == 2, "fenced");
  check(extractJson("<think>maybe {\"wrong\": 1}</think>{\"right\": true}")["right"] == true, "thinking left out");
  check(extractJson("{broken {\"b\": 2}")["b"] == 2, "the first object that parses");
  bool threw = false;
  try {
    extractJson("No JSON here.");
  }
  catch (const LlmError&) {
    threw = true;
  }
  check(threw, "no JSON");
}

} // namespace

int
main(int argc, char** argv)
{
  if (argc < 2) {
    std::fprintf(stderr, "Usage: test_core <examples/home/vscpl2drv-llm.json>\n");
    return 2;
  }
  DriverConfig cfg = loadConfig(argv[1]);
  cfg.rules.file.clear();
  testutil::TempDir dir("vscpl2drv-llm-core");
  testConfig(cfg);
  testState(cfg);
  testActions(cfg);
  testRules(cfg, dir.path());
  testReports(cfg);
  testJson();
  // The other examples must load too (their secret files are not here)
  for (int i = 2; i < argc; i++) {
    std::ifstream f(argv[i]);
    std::stringstream ss;
    ss << f.rdbuf();
    try {
      json j = json::parse(ss.str(), nullptr, true, true);
      if (j.contains("http")) {
        j["http"].erase("token-file");
      }
      if (j.contains("reports") && j["reports"].contains("webhook")) {
        j["reports"]["webhook"].erase("token-file");
      }
      const DriverConfig other = parseConfig(j.dump(), argv[i]);
      State st(other);
      Rules rules(other);
      check(!other.sources.empty() && !ruleSchema(other).dump().empty(), std::string("example ") + argv[i]);
    }
    catch (const std::exception& e) {
      check(false, std::string("example ") + argv[i] + ": " + e.what());
    }
  }
  {
    // The example rules file fits the home example
    DriverConfig withRules = cfg;
    withRules.rules.file   = std::string(argv[1]).substr(0, std::string(argv[1]).rfind("/home/")) + "/rules/rules.json";
    Rules rules(withRules);
    try {
      rules.load();
      check(6 == rules.list().size(), "examples/rules/rules.json");
    }
    catch (const std::exception& e) {
      check(false, std::string("examples/rules/rules.json: ") + e.what());
    }
  }
  return testutil::result("test_core");
}
