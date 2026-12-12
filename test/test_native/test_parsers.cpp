#include <unity.h>

#include <deque>
#include <map>
#include <string>
#include <vector>

#include "modem/AtParser.h"
#include "modem/AtResponseParser.h"
#include "modem/AtSession.h"
#include "network/Backoff.h"
#include "network/NetworkParser.h"
#include "network/NetworkService.h"

void setUp(void) {}
void tearDown(void) {}

static void feedText(AtResponseParser& parser, const char* text) {
  while (*text) parser.feed(*text++);
}

struct FakeResponse {
  std::string text;
  uint32_t delayMs;
  bool noResponse;
  FakeResponse(const std::string& value, uint32_t delay = 0, bool none = false)
      : text(value), delayMs(delay), noResponse(none) {}
};

class FakeAtTransport : public IAtTransport {
 public:
  void addResponse(const std::string& command, const std::string& response, uint32_t delay = 0) {
    scripts_[command].push_back(FakeResponse(response, delay));
  }
  void addNoResponse(const std::string& command) {
    scripts_[command].push_back(FakeResponse("", 0, true));
  }
  void write(const char* data, size_t length) override {
    output_.append(data, length);
    size_t delimiter;
    while ((delimiter = output_.find("\r\n")) != std::string::npos) {
      const std::string command = output_.substr(0, delimiter);
      output_.erase(0, delimiter + 2);
      sent_.push_back(command);
      FakeResponse script("AT\r\nOK\r\n");
      bool found = false;
      std::map<std::string, std::deque<FakeResponse> >::iterator it = scripts_.find(command);
      if (it != scripts_.end() && !it->second.empty()) {
        script = it->second.front();
        it->second.pop_front();
        found = true;
      }
      if (!found && command != "AT") continue;
      if (script.noResponse || script.text.empty()) continue;
      pending_.push_back(Pending{nowMs_ + script.delayMs, script.text, 0});
    }
  }
  bool read(char& byte) override {
    if (pending_.empty() || pending_.front().dueAt > nowMs_) return false;
    Pending& event = pending_.front();
    if (event.offset >= event.text.size()) { pending_.pop_front(); return read(byte); }
    byte = event.text[event.offset++];
    if (event.offset >= event.text.size()) pending_.pop_front();
    return true;
  }
  uint32_t nowMs() const override { return nowMs_; }
  void idle(uint16_t durationMs) override { nowMs_ += durationMs; }
  void advance(uint32_t durationMs) { nowMs_ += durationMs; }
  const std::vector<std::string>& sent() const { return sent_; }
 private:
  struct Pending { uint32_t dueAt; std::string text; size_t offset; };
  uint32_t nowMs_ = 0;
  std::string output_;
  std::map<std::string, std::deque<FakeResponse> > scripts_;
  std::deque<Pending> pending_;
  std::vector<std::string> sent_;
};

class AtEventSpy : public IAtEventSink {
 public:
  void onAtLine(AtLineType type, const std::string& line) override {
    types.push_back(type);
    lines.push_back(line);
  }
  void onAtCommandSent(const std::string& command) override {
    if (session && command == "AT+CSQ" && !nestedAttempted) {
      nestedAttempted = true;
      nestedResult = session->sendCommand("AT+CPIN?", "+CPIN:", 10);
    }
  }
  AtSession* session = nullptr;
  bool nestedAttempted = false;
  AtResult nestedResult;
  std::vector<AtLineType> types;
  std::vector<std::string> lines;
};

static AtResult successfulResult(const std::string& response) {
  AtResult result;
  result.success = true;
  result.response = response;
  return result;
}

class FakeModem : public IModemCommand {
 public:
  void add(const std::string& command, const AtResult& result) { results_[command].push_back(result); }
  AtResult sendCommand(const char* command, const char*, uint32_t,
                       AtRetryPolicy, uint8_t) override {
    calls.push_back(command);
    std::map<std::string, std::deque<AtResult> >::iterator it = results_.find(command);
    if (it == results_.end() || it->second.empty()) {
      AtResult missing;
      missing.error = AtError::UNEXPECTED_RESPONSE;
      return missing;
    }
    AtResult result = it->second.front();
    it->second.pop_front();
    return result;
  }
  std::vector<std::string> calls;
 private:
  std::map<std::string, std::deque<AtResult> > results_;
};

class NetworkObserverSpy : public INetworkObserver {
 public:
  void onNetworkStateChanged(NetworkState, NetworkState current, const char*) override { states.push_back(current); }
  void onNetworkCommandResult(const char*, const AtResult&) override {}
  void onNetworkStatus(const NetworkStatus& value) override { latest = value; }
  std::vector<NetworkState> states;
  NetworkStatus latest;
};

void test_detects_known_urc_prefixes() {
  TEST_ASSERT_TRUE(AtParser::isUrc("+CEREG: 1"));
  TEST_ASSERT_TRUE(AtParser::isUrc("+CMTI: \"SM\",1"));
  TEST_ASSERT_FALSE(AtParser::isUrc("+CSQ: 18,99"));
}

void test_extracts_quoted_values_and_rejects_unquoted_values() {
  std::string value;
  TEST_ASSERT_TRUE(AtParser::parseQuotedValue("+CPIN: \"READY\"", value));
  TEST_ASSERT_EQUAL_STRING("READY", value.c_str());
  TEST_ASSERT_FALSE(AtParser::parseQuotedValue("+CPIN: READY", value));
}

void test_parses_first_integer_and_rejects_text_only() {
  int value = -1;
  TEST_ASSERT_TRUE(AtParser::parseFirstInteger("+CSQ: 17,99", value));
  TEST_ASSERT_EQUAL_INT(17, value);
  TEST_ASSERT_FALSE(AtParser::parseFirstInteger("OK", value));
}

void test_trims_ascii_whitespace() {
  TEST_ASSERT_EQUAL_STRING("value", AtParser::trim("  value \r\n").c_str());
}

void test_masks_imei_imsi_and_iccid_shapes() {
  TEST_ASSERT_EQUAL_STRING("***********2345", AtParser::maskIdentifier("123456789012345").c_str());
  TEST_ASSERT_EQUAL_STRING("***************6789", AtParser::maskIdentifier("1234567890123456789").c_str());
  TEST_ASSERT_EQUAL_STRING("***", AtParser::maskIdentifier("123").c_str());
  TEST_ASSERT_EQUAL_STRING("", AtParser::maskIdentifier("").c_str());
}

void test_accepts_empty_success_response_for_at_probe() {
  AtResponseParser parser("AT", "OK");
  feedText(parser, "AT\r\n\r\nOK\r\n");
  TEST_ASSERT_TRUE(parser.complete());
  TEST_ASSERT_TRUE(parser.success());
  TEST_ASSERT_EQUAL_STRING("", parser.response().c_str());
}

void test_rejects_modem_error_response() {
  AtResponseParser parser("AT+CSQ", "+CSQ:");
  feedText(parser, "AT+CSQ\r\nERROR\r\n");
  TEST_ASSERT_TRUE(parser.complete());
  TEST_ASSERT_TRUE(parser.modemError());
  TEST_ASSERT_FALSE(parser.success());
  TEST_ASSERT_EQUAL_STRING("ERROR\n", parser.response().c_str());
}

void test_rejects_cme_error_response() {
  AtResponseParser parser("AT+CPIN?", "+CPIN:");
  feedText(parser, "+CME ERROR:  SIM busy\r\n");
  TEST_ASSERT_TRUE(parser.modemError());
  TEST_ASSERT_FALSE(parser.success());
  TEST_ASSERT_EQUAL_STRING("+CME ERROR:  SIM busy\n", parser.response().c_str());
}

void test_rejects_cms_error_response() {
  AtResponseParser parser("AT+CMGS", "OK");
  feedText(parser, "+CMS ERROR: 500\r\n");
  TEST_ASSERT_TRUE(parser.modemError());
  TEST_ASSERT_FALSE(parser.success());
  TEST_ASSERT_EQUAL_STRING("+CMS ERROR: 500\n", parser.response().c_str());
}

void test_parses_fragmented_serial_bytes() {
  AtResponseParser parser("AT+CSQ", "+CSQ:");
  const char* chunks[] = {"AT+", "CSQ\r", "\n+CS", "Q: 18", ",99\r", "\nO", "K\r\n"};
  for (size_t i = 0; i < sizeof(chunks) / sizeof(chunks[0]); ++i) feedText(parser, chunks[i]);
  TEST_ASSERT_TRUE(parser.success());
  TEST_ASSERT_EQUAL_STRING("+CSQ: 18,99\n", parser.response().c_str());
}

void test_collects_multiple_response_lines_and_ignores_command_echo() {
  AtResponseParser parser("AT+CGDCONT?", "+CGDCONT:");
  feedText(parser, "AT+CGDCONT?\r\n+CGDCONT: 1,\"IP\",\"internet.itelcel.com\"\r\n+CGDCONT: 2,\"IPV6\",\"\"\r\nOK\r\n");
  TEST_ASSERT_TRUE(parser.success());
  TEST_ASSERT_EQUAL_STRING("+CGDCONT: 1,\"IP\",\"internet.itelcel.com\"\n+CGDCONT: 2,\"IPV6\",\"\"\n", parser.response().c_str());
}

void test_routes_urc_while_accepting_matching_registration_response() {
  AtResponseParser parser("AT+CEREG?", "+CEREG:");
  feedText(parser, "AT+CEREG?\r\n+CMTI: \"SM\",1\r\n+CEREG: 0,1\r\nOK\r\n");
  TEST_ASSERT_TRUE(parser.success());
  TEST_ASSERT_EQUAL_UINT32(1, parser.urcCount());
  TEST_ASSERT_EQUAL_STRING("+CEREG: 0,1\n", parser.response().c_str());
}

void test_rejects_empty_expected_response() {
  AtResponseParser parser("AT+CPIN?", "+CPIN:");
  feedText(parser, "OK\r\n");
  TEST_ASSERT_TRUE(parser.complete());
  TEST_ASSERT_FALSE(parser.success());
}

void test_rejects_unexpected_response_line() {
  AtResponseParser parser("AT+CSQ", "+CSQ:");
  feedText(parser, "+OTHER: 1\r\nOK\r\n");
  TEST_ASSERT_TRUE(parser.complete());
  TEST_ASSERT_FALSE(parser.success());
  TEST_ASSERT_EQUAL_UINT32(1, parser.unexpectedCount());
}

void test_fails_when_line_buffer_limit_is_exceeded() {
  AtResponseParser parser("AT", "OK", 4, 64);
  feedText(parser, "ABCDE\r\n");
  TEST_ASSERT_TRUE(parser.complete());
  TEST_ASSERT_TRUE(parser.overflowed());
  TEST_ASSERT_FALSE(parser.success());
  TEST_ASSERT_EQUAL(AtLineType::OVERFLOW, parser.lastLineType());
}

void test_fails_when_response_buffer_limit_is_exceeded() {
  AtResponseParser parser("AT+X", "OK", 32, 8);
  feedText(parser, "12345678\r\n");
  TEST_ASSERT_TRUE(parser.overflowed());
  TEST_ASSERT_FALSE(parser.success());
}

void test_parses_cereg_home_roaming_and_searching() {
  RegistrationState state = RegistrationState::UNKNOWN;
  TEST_ASSERT_TRUE(NetworkParser::parseRegistration("+CEREG: 0,1\n", state));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RegistrationState::HOME), static_cast<int>(state));
  TEST_ASSERT_TRUE(NetworkParser::parseRegistration("+CEREG: 2,5\n", state));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RegistrationState::ROAMING), static_cast<int>(state));
  TEST_ASSERT_TRUE(NetworkParser::parseRegistration("+CEREG: 2,2\n", state));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RegistrationState::SEARCHING), static_cast<int>(state));
  TEST_ASSERT_TRUE(NetworkParser::parseRegistration("+CEREG: 2,3\n", state));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(RegistrationState::DENIED), static_cast<int>(state));
}

void test_parses_sim_absent_and_locked_states() {
  SimState state = SimState::UNKNOWN;
  TEST_ASSERT_TRUE(NetworkParser::parseSimState("+CPIN: NOT INSERTED\n", state));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SimState::NOT_INSERTED), static_cast<int>(state));
  TEST_ASSERT_TRUE(NetworkParser::parseSimState("+CPIN: SIM PIN\n", state));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SimState::PIN_REQUIRED), static_cast<int>(state));
  TEST_ASSERT_TRUE(NetworkParser::parseSimState("+CPIN: SIM PUK\n", state));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SimState::PUK_REQUIRED), static_cast<int>(state));
}

void test_converts_csq_values_and_keeps_unknowns_unknown() {
  SignalInfo signal;
  TEST_ASSERT_TRUE(NetworkParser::parseSignal("+CSQ: 0,99\n", signal));
  TEST_ASSERT_TRUE(signal.known);
  TEST_ASSERT_EQUAL_INT(-113, signal.dbm);
  TEST_ASSERT_TRUE(NetworkParser::parseSignal("+CSQ: 31,0\n", signal));
  TEST_ASSERT_EQUAL_INT(-51, signal.dbm);
  TEST_ASSERT_TRUE(NetworkParser::parseSignal("+CSQ: 99,99\n", signal));
  TEST_ASSERT_FALSE(signal.known);
  TEST_ASSERT_TRUE(NetworkParser::parseSignal("+CSQ: 102,99\n", signal));
  TEST_ASSERT_TRUE(signal.known);
  TEST_ASSERT_EQUAL_INT(-114, signal.dbm);
}

void test_validates_ipv4_and_ipv6_addresses() {
  TEST_ASSERT_TRUE(NetworkParser::isValidIpAddress("10.24.1.9"));
  TEST_ASSERT_TRUE(NetworkParser::isValidIpAddress("2001:db8::1"));
  TEST_ASSERT_FALSE(NetworkParser::isValidIpAddress("256.1.1.1"));
  TEST_ASSERT_FALSE(NetworkParser::isValidIpAddress("10.1.2"));
  TEST_ASSERT_FALSE(NetworkParser::isValidIpAddress("0.0.0.0"));
  TEST_ASSERT_FALSE(NetworkParser::isValidIpAddress("1:::2"));
  TEST_ASSERT_FALSE(NetworkParser::isValidIpAddress(":1:2:3:4:5:6:7:8"));
  TEST_ASSERT_FALSE(NetworkParser::isValidIpAddress("1:2:3:4:5:6:7:8:"));
}

void test_parses_pdp_context_activation_and_address() {
  bool defined = false, active = false;
  std::string apn, address;
  TEST_ASSERT_TRUE(NetworkParser::parsePdpContext("+CGDCONT: 1,\"IP\",\"internet.itelcel.com\"\n", 1, defined, apn));
  TEST_ASSERT_TRUE(defined);
  TEST_ASSERT_EQUAL_STRING("internet.itelcel.com", apn.c_str());
  TEST_ASSERT_TRUE(NetworkParser::parsePdpActivation("+CGACT: 1,0\n", 1, active));
  TEST_ASSERT_FALSE(active);
  TEST_ASSERT_TRUE(NetworkParser::parsePdpAddress("+CGPADDR: 1,\"10.20.30.40\"\n", 1, address));
  TEST_ASSERT_EQUAL_STRING("10.20.30.40", address.c_str());
  TEST_ASSERT_FALSE(NetworkParser::parsePdpAddress("+CGPADDR: 1,\"0.0.0.0\"\n", 1, address));
  bool attached = false;
  TEST_ASSERT_TRUE(NetworkParser::parsePacketAttachment("+CGATT: 1\n", attached));
  TEST_ASSERT_TRUE(attached);
}

void test_parses_operator_and_sanitized_system_summary() {
  std::string name, rat, service;
  TEST_ASSERT_TRUE(NetworkParser::parseOperator("+COPS: 0,0,\"Telcel\",7\n", name));
  TEST_ASSERT_EQUAL_STRING("Telcel", name.c_str());
  TEST_ASSERT_TRUE(NetworkParser::parseSystemInfo("+CPSI: LTE,Online,334020,0x1234,987654\n", rat, service));
  TEST_ASSERT_EQUAL_STRING("LTE", rat.c_str());
  TEST_ASSERT_EQUAL_STRING("Online", service.c_str());
}

void test_parses_sim_service_provider_separately_from_serving_operator() {
  std::string serving, spn;
  TEST_ASSERT_TRUE(NetworkParser::parseOperator("+COPS: 0,0,\"AT&T\",7\n", serving));
  TEST_ASSERT_TRUE(NetworkParser::parseSimServiceProvider("+CSPN: \"Telcel\",0\n", spn));
  TEST_ASSERT_EQUAL_STRING("AT&T", serving.c_str());
  TEST_ASSERT_EQUAL_STRING("Telcel", spn.c_str());
}

void test_backoff_grows_is_capped_and_resets() {
  Backoff backoff(10, 35);
  TEST_ASSERT_EQUAL_UINT32(10, backoff.next());
  TEST_ASSERT_EQUAL_UINT32(20, backoff.next());
  TEST_ASSERT_EQUAL_UINT32(35, backoff.next());
  TEST_ASSERT_EQUAL_UINT32(35, backoff.next());
  backoff.reset();
  TEST_ASSERT_EQUAL_UINT32(10, backoff.next());
}

void test_at_session_retries_only_a_safe_read_after_late_response_quarantine() {
  FakeAtTransport transport;
  transport.addResponse("AT+CSQ", "AT+CSQ\r\n+CEREG: 1\r\n+CSQ: 3,99\r\nOK\r\n+CEREG: 0", 150);
  transport.addResponse("AT+CSQ", "AT+CSQ\r\n+CSQ: 18,99\r\nOK\r\n");
  AtEventSpy observer;
  AtSessionConfig config(256, 1024, 50, 500, 100, 2, 1);
  AtSession session(transport, &observer, config);
  observer.session = &session;
  const AtResult result = session.sendCommand("AT+CSQ", "+CSQ:", 100, AtRetryPolicy::READ_ONLY, 1);
  TEST_ASSERT_TRUE(result.success);
  TEST_ASSERT_EQUAL_UINT32(2, result.attempts);
  TEST_ASSERT_EQUAL_UINT32(1, result.timeoutCount);
  TEST_ASSERT_TRUE(result.timeoutDurationMs >= 100);
  TEST_ASSERT_TRUE(result.recovered);
  TEST_ASSERT_EQUAL_STRING("+CSQ: 18,99\n", result.response.c_str());
  TEST_ASSERT_EQUAL_UINT32(3, transport.sent().size());
  TEST_ASSERT_EQUAL_STRING("AT", transport.sent()[1].c_str());
  bool urcObserved = false;
  for (size_t i = 0; i < observer.types.size(); ++i)
    if (observer.types[i] == AtLineType::URC) urcObserved = true;
  TEST_ASSERT_TRUE(urcObserved);
}

void test_at_session_enforces_one_active_transaction() {
  FakeAtTransport transport;
  transport.addResponse("AT+CSQ", "AT+CSQ\r\n+CSQ: 15,99\r\nOK\r\n");
  AtEventSpy observer;
  AtSession session(transport, &observer);
  observer.session = &session;
  const AtResult result = session.sendCommand("AT+CSQ", "+CSQ:", 50);
  TEST_ASSERT_TRUE(result.success);
  TEST_ASSERT_TRUE(observer.nestedAttempted);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AtError::BUSY), static_cast<int>(observer.nestedResult.error));
  TEST_ASSERT_EQUAL_UINT32(1, transport.sent().size());
}

void test_at_session_caps_retries_and_reports_timeout() {
  FakeAtTransport transport;
  transport.addNoResponse("AT+CSQ");
  transport.addNoResponse("AT+CSQ");
  AtSessionConfig config(256, 1024, 5, 50, 20, 1, 1);
  AtSession session(transport, nullptr, config);
  const AtResult result = session.sendCommand("AT+CSQ", "+CSQ:", 10, AtRetryPolicy::READ_ONLY, 5);
  TEST_ASSERT_FALSE(result.success);
  TEST_ASSERT_TRUE(result.timeout);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AtError::TIMEOUT), static_cast<int>(result.error));
  TEST_ASSERT_EQUAL_UINT32(2, result.attempts);
}

void test_at_session_never_retries_commands_outside_safe_read_whitelist() {
  FakeAtTransport transport;
  transport.addNoResponse("AT+CGACT=1,1");
  AtSessionConfig config(256, 1024, 5, 50, 20, 1, 1);
  AtSession session(transport, nullptr, config);
  const AtResult result = session.sendCommand("AT+CGACT=1,1", "OK", 10, AtRetryPolicy::READ_ONLY, 1);
  TEST_ASSERT_TRUE(result.timeout);
  TEST_ASSERT_EQUAL_UINT32(1, result.attempts);
  TEST_ASSERT_EQUAL_UINT32(1, transport.sent().size());
}

void test_at_session_does_not_retry_terminal_error_for_safe_read() {
  FakeAtTransport transport;
  transport.addResponse("AT+CSQ", "AT+CSQ\r\n+CME ERROR: 30\r\n");
  AtSessionConfig config(256, 1024, 5, 50, 20, 1, 1);
  AtSession session(transport, nullptr, config);
  const AtResult result = session.sendCommand("AT+CSQ", "+CSQ:", 10, AtRetryPolicy::READ_ONLY, 1);
  TEST_ASSERT_FALSE(result.success);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AtError::MODEM_ERROR), static_cast<int>(result.error));
  TEST_ASSERT_EQUAL_UINT32(1, result.attempts);
  TEST_ASSERT_EQUAL_UINT32(1, transport.sent().size());
}

void test_at_session_reports_communication_lost_when_resync_fails() {
  FakeAtTransport transport;
  transport.addNoResponse("AT+CSQ");
  transport.addNoResponse("AT");
  AtSessionConfig config(256, 1024, 5, 30, 10, 1, 0);
  AtSession session(transport, nullptr, config);
  const AtResult first = session.sendCommand("AT+CSQ", "+CSQ:", 10);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AtError::TIMEOUT), static_cast<int>(first.error));
  const AtResult next = session.sendCommand("AT+CPIN?", "+CPIN:", 10);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AtError::COMMUNICATION_LOST), static_cast<int>(next.error));
  TEST_ASSERT_FALSE(session.synchronized());
}

void test_network_service_reaches_online_after_pdp_activation_and_tolerates_cops_error() {
  FakeModem modem;
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,1\n"));
  modem.add("AT+CGATT?", successfulResult("+CGATT: 1\n"));
  modem.add("AT+CGDCONT?", successfulResult("+CGDCONT: 1,\"IP\",\"internet.itelcel.com\"\n"));
  modem.add("AT+CGACT?", successfulResult("+CGACT: 1,0\n"));
  modem.add("AT+CGACT=1,1", successfulResult(""));
  modem.add("AT+CGACT?", successfulResult("+CGACT: 1,1\n"));
  modem.add("AT+CGPADDR=1", successfulResult("+CGPADDR: 1,\"10.20.30.40\"\n"));
  modem.add("AT+CSQ", successfulResult("+CSQ: 20,99\n"));
  modem.add("AT+CPSI?", successfulResult("+CPSI: LTE,Online,334020,0x1234,987654\n"));
  AtResult copsError;
  copsError.error = AtError::MODEM_ERROR;
  modem.add("AT+COPS?", copsError);
  modem.add("AT+CSPN?", copsError);
  NetworkObserverSpy observer;
  NetworkService service(modem, &observer, NetworkServiceConfig(100, 10000, 10, 40, 20, 30, 50, 60));
  service.begin(0, true);
  for (int i = 0; i < 10; ++i) service.loop(0);
  for (int i = 0; i < 10; ++i) service.loop(1000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::ONLINE), static_cast<int>(service.state()));
  TEST_ASSERT_TRUE(service.status().pdpReady);
  TEST_ASSERT_EQUAL_STRING("10.20.30.40", service.status().ipAddress.c_str());
  TEST_ASSERT_EQUAL_STRING("internet.itelcel.com", service.status().apn.c_str());
  TEST_ASSERT_EQUAL_INT(-73, service.status().signal.dbm);
  TEST_ASSERT_EQUAL_STRING("LTE", service.status().radioTechnology.c_str());
  TEST_ASSERT_TRUE(observer.states.size() >= 5);
  bool sawActivation = false, sawOnline = false;
  for (size_t i = 0; i < observer.states.size(); ++i) {
    if (observer.states[i] == NetworkState::ACTIVATING_PDP) sawActivation = true;
    if (observer.states[i] == NetworkState::ONLINE) sawOnline = true;
  }
  TEST_ASSERT_TRUE(sawActivation);
  TEST_ASSERT_TRUE(sawOnline);
  for (size_t i = 0; i < modem.calls.size(); ++i)
    TEST_ASSERT_TRUE(modem.calls[i].find("AT+CGDCONT=") != 0);
}

void test_at_session_holds_pdp_activation_transaction_for_late_terminal_response() {
  FakeAtTransport transport;
  transport.addResponse("AT+CGACT=1,1", "AT+CGACT=1,1\r\nOK\r\n", 12000);
  AtSessionConfig config(256, 1024, 5, 50, 20, 1, 1, 30000);
  AtSession session(transport, nullptr, config);
  const AtResult initial = session.sendCommand("AT+CGACT=1,1", "OK", 10000);
  TEST_ASSERT_TRUE(initial.timeout);
  TEST_ASSERT_TRUE(initial.operationPending);
  TEST_ASSERT_TRUE(session.hasPendingOperation());
  const size_t sentBeforeProbe = transport.sent().size();
  const AtResult blocked = session.sendCommand("AT+CGACT?", "OK", 100);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AtError::OPERATION_PENDING), static_cast<int>(blocked.error));
  TEST_ASSERT_EQUAL_UINT32(sentBeforeProbe, transport.sent().size());
  transport.advance(2000);
  const AtResult late = session.pollPendingOperation();
  TEST_ASSERT_TRUE(late.success);
  TEST_ASSERT_TRUE(late.lateResponse);
  TEST_ASSERT_FALSE(session.hasPendingOperation());
  TEST_ASSERT_EQUAL_UINT32(12000, late.elapsedMs);
  TEST_ASSERT_EQUAL_UINT32(1, transport.sent().size());
}

void test_at_session_expires_uncertain_activation_without_repeating_write() {
  FakeAtTransport transport;
  transport.addNoResponse("AT+CGACT=1,1");
  transport.addResponse("AT", "OK\r\n");
  AtSessionConfig config(256, 1024, 5, 50, 20, 1, 1, 500);
  AtSession session(transport, nullptr, config);
  const AtResult initial = session.sendCommand("AT+CGACT=1,1", "OK", 100);
  TEST_ASSERT_TRUE(initial.operationPending);
  transport.advance(500);
  const AtResult expired = session.pollPendingOperation();
  TEST_ASSERT_TRUE(expired.timeout);
  TEST_ASSERT_FALSE(expired.operationPending);
  TEST_ASSERT_FALSE(session.synchronized());
  TEST_ASSERT_EQUAL_UINT32(1, transport.sent().size());
  const AtResult probe = session.sendCommand("AT+CGACT?", "OK", 100);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(AtError::COMMUNICATION_LOST), static_cast<int>(probe.error));
  TEST_ASSERT_EQUAL_UINT32(2, transport.sent().size());
  TEST_ASSERT_EQUAL_STRING("AT", transport.sent()[1].c_str());
}

void test_network_service_tracks_no_coverage_and_backoff() {
  FakeModem modem;
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,2\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,1\n"));
  NetworkObserverSpy observer;
  NetworkService service(modem, &observer, NetworkServiceConfig(100, 1000, 10, 40, 20, 30, 50, 60));
  service.begin(0, true);
  service.loop(0);
  service.loop(0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::NO_COVERAGE), static_cast<int>(service.state()));
  const size_t callCount = modem.calls.size();
  service.loop(9);
  TEST_ASSERT_EQUAL_UINT32(callCount, modem.calls.size());
  service.loop(10);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::REGISTERING), static_cast<int>(service.state()));
  service.loop(10);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::CHECKING_PDP), static_cast<int>(service.state()));
}

void test_network_service_marks_sim_absent_unavailable() {
  FakeModem modem;
  modem.add("AT+CPIN?", successfulResult("+CPIN: NOT INSERTED\n"));
  NetworkService service(modem, nullptr, NetworkServiceConfig(100, 1000, 10, 40, 20, 30, 50, 60));
  service.begin(0, true);
  service.loop(0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::SIM_UNAVAILABLE), static_cast<int>(service.state()));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(SimState::NOT_INSERTED), static_cast<int>(service.status().sim));
}

void test_network_service_never_rewrites_missing_apn_context() {
  FakeModem modem;
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,1\n"));
  modem.add("AT+CGATT?", successfulResult("+CGATT: 1\n"));
  modem.add("AT+CGDCONT?", successfulResult(""));
  NetworkService service(modem, nullptr, NetworkServiceConfig(100, 1000, 10, 40, 20, 30, 50, 60));
  service.begin(0, true);
  for (int i = 0; i < 4; ++i) service.loop(0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::DISCONNECTED), static_cast<int>(service.state()));
  for (size_t i = 0; i < modem.calls.size(); ++i)
    TEST_ASSERT_TRUE(modem.calls[i].find("AT+CGDCONT=") != 0);
}

void test_network_service_enters_recovery_after_timeout_and_resumes_without_reset() {
  FakeModem modem;
  AtResult timeout;
  timeout.timeout = true;
  timeout.error = AtError::TIMEOUT;
  modem.add("AT+CPIN?", timeout);
  modem.add("AT", successfulResult(""));
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  NetworkObserverSpy observer;
  NetworkService service(modem, &observer, NetworkServiceConfig(100, 1000, 10, 40, 20, 30, 50, 60));
  service.begin(0, true);
  service.loop(0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::RECOVERING), static_cast<int>(service.state()));
  service.loop(9);
  TEST_ASSERT_EQUAL_UINT32(1, modem.calls.size());
  service.loop(10);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::CHECKING_SIM), static_cast<int>(service.state()));
  service.loop(260);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::REGISTERING), static_cast<int>(service.state()));
  TEST_ASSERT_EQUAL_UINT32(3, modem.calls.size());
  TEST_ASSERT_EQUAL_STRING("AT", modem.calls[1].c_str());
}

void test_network_service_attaches_packet_domain_only_after_registered() {
  FakeModem modem;
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,1\n"));
  modem.add("AT+CGATT?", successfulResult("+CGATT: 0\n"));
  modem.add("AT", successfulResult(""));
  modem.add("AT+CGATT=1", successfulResult(""));
  NetworkService service(modem, nullptr, NetworkServiceConfig(100, 1000, 10, 40, 20, 30, 50, 60));
  service.begin(0, true);
  service.loop(0);
  service.loop(0);
  service.loop(0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::RECOVERING), static_cast<int>(service.state()));
  service.loop(10);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::REGISTERING), static_cast<int>(service.state()));
  TEST_ASSERT_EQUAL_STRING("AT+CGATT=1", modem.calls[4].c_str());
}

void test_network_service_preserves_confirmed_pdp_during_verification_then_expires_it() {
  FakeModem modem;
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,1\n"));
  modem.add("AT+CGATT?", successfulResult("+CGATT: 1\n"));
  modem.add("AT+CGDCONT?", successfulResult("+CGDCONT: 1,\"IP\",\"internet.itelcel.com\"\n"));
  modem.add("AT+CGACT?", successfulResult("+CGACT: 1,1\n"));
  modem.add("AT+CGPADDR=1", successfulResult("+CGPADDR: 1,10.20.30.40\n"));
  modem.add("AT+CSQ", successfulResult("+CSQ: 20,99\n"));
  modem.add("AT+CPSI?", successfulResult("+CPSI: LTE,Online\n"));
  modem.add("AT+COPS?", successfulResult("+COPS: 0,0,\"AT&T\",7\n"));
  modem.add("AT+CSPN?", successfulResult("+CSPN: \"Telcel\",0\n"));
  NetworkService service(modem, nullptr, NetworkServiceConfig(100, 10000, 10, 40, 20, 30, 50, 60, 1500));
  service.begin(0, true);
  for (int i = 0; i < 12; ++i) service.loop(0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::ONLINE), static_cast<int>(service.state()));
  TEST_ASSERT_TRUE(service.status().pdpReady);
  service.loop(100);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::CHECKING_SIM), static_cast<int>(service.state()));
  TEST_ASSERT_TRUE(service.status().pdpReady);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(VerificationState::IN_PROGRESS), static_cast<int>(service.status().verification));
  service.loop(1601);
  TEST_ASSERT_FALSE(service.status().pdpReady);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PdpAvailability::UNKNOWN), static_cast<int>(service.status().pdpAvailability));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(VerificationState::STALE), static_cast<int>(service.status().verification));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InternetReachability::NOT_TESTED), static_cast<int>(service.status().internet));
}

void test_network_service_invalidates_confirmed_pdp_on_lte_registration_loss() {
  FakeModem modem;
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,1\n"));
  modem.add("AT+CGATT?", successfulResult("+CGATT: 1\n"));
  modem.add("AT+CGDCONT?", successfulResult("+CGDCONT: 1,\"IP\",\"internet.itelcel.com\"\n"));
  modem.add("AT+CGACT?", successfulResult("+CGACT: 1,1\n"));
  modem.add("AT+CGPADDR=1", successfulResult("+CGPADDR: 1,10.20.30.40\n"));
  modem.add("AT+CSQ", successfulResult("+CSQ: 20,99\n"));
  modem.add("AT+CPSI?", successfulResult("+CPSI: LTE,Online\n"));
  modem.add("AT+COPS?", successfulResult("+COPS: 0,0,\"AT&T\",7\n"));
  modem.add("AT+CSPN?", successfulResult("+CSPN: \"Telcel\",0\n"));
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,0\n"));
  NetworkService service(modem, nullptr, NetworkServiceConfig(100, 10000, 10, 40, 20, 30, 50, 60));
  service.begin(0, true);
  for (int i = 0; i < 12; ++i) service.loop(0);
  TEST_ASSERT_TRUE(service.status().pdpReady);
  service.loop(100);  // Start periodic verification.
  service.loop(100);  // SIM.
  service.loop(100);  // Registration loss is authoritative.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::NO_COVERAGE), static_cast<int>(service.state()));
  TEST_ASSERT_FALSE(service.status().pdpReady);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PdpAvailability::UNAVAILABLE), static_cast<int>(service.status().pdpAvailability));
}

void test_network_service_invalidates_confirmed_pdp_on_context_deactivation() {
  FakeModem modem;
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,1\n"));
  modem.add("AT+CGATT?", successfulResult("+CGATT: 1\n"));
  modem.add("AT+CGDCONT?", successfulResult("+CGDCONT: 1,\"IP\",\"internet.itelcel.com\"\n"));
  modem.add("AT+CGACT?", successfulResult("+CGACT: 1,1\n"));
  modem.add("AT+CGPADDR=1", successfulResult("+CGPADDR: 1,10.20.30.40\n"));
  modem.add("AT+CSQ", successfulResult("+CSQ: 20,99\n"));
  modem.add("AT+CPSI?", successfulResult("+CPSI: LTE,Online\n"));
  modem.add("AT+COPS?", successfulResult("+COPS: 0,0,\"AT&T\",7\n"));
  modem.add("AT+CSPN?", successfulResult("+CSPN: \"Telcel\",0\n"));
  modem.add("AT+CPIN?", successfulResult("+CPIN: READY\n"));
  modem.add("AT+CEREG?", successfulResult("+CEREG: 0,1\n"));
  modem.add("AT+CGATT?", successfulResult("+CGATT: 1\n"));
  modem.add("AT+CGDCONT?", successfulResult("+CGDCONT: 1,\"IP\",\"internet.itelcel.com\"\n"));
  modem.add("AT+CGACT?", successfulResult("+CGACT: 1,0\n"));
  NetworkService service(modem, nullptr, NetworkServiceConfig(100, 10000, 10, 40, 20, 30, 50, 60));
  service.begin(0, true);
  for (int i = 0; i < 12; ++i) service.loop(0);
  TEST_ASSERT_TRUE(service.status().pdpReady);
  service.loop(100);  // Start periodic verification.
  for (int i = 0; i < 5; ++i) service.loop(100);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NetworkState::ACTIVATING_PDP), static_cast<int>(service.state()));
  TEST_ASSERT_FALSE(service.status().pdpReady);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PdpAvailability::UNAVAILABLE), static_cast<int>(service.status().pdpAvailability));
  for (size_t i = 0; i < modem.calls.size(); ++i)
    TEST_ASSERT_TRUE(modem.calls[i] != "AT+CGACT=1,1");
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_detects_known_urc_prefixes);
  RUN_TEST(test_extracts_quoted_values_and_rejects_unquoted_values);
  RUN_TEST(test_parses_first_integer_and_rejects_text_only);
  RUN_TEST(test_trims_ascii_whitespace);
  RUN_TEST(test_masks_imei_imsi_and_iccid_shapes);
  RUN_TEST(test_accepts_empty_success_response_for_at_probe);
  RUN_TEST(test_rejects_modem_error_response);
  RUN_TEST(test_rejects_cme_error_response);
  RUN_TEST(test_rejects_cms_error_response);
  RUN_TEST(test_parses_fragmented_serial_bytes);
  RUN_TEST(test_collects_multiple_response_lines_and_ignores_command_echo);
  RUN_TEST(test_routes_urc_while_accepting_matching_registration_response);
  RUN_TEST(test_rejects_empty_expected_response);
  RUN_TEST(test_rejects_unexpected_response_line);
  RUN_TEST(test_fails_when_line_buffer_limit_is_exceeded);
  RUN_TEST(test_fails_when_response_buffer_limit_is_exceeded);
  RUN_TEST(test_parses_cereg_home_roaming_and_searching);
  RUN_TEST(test_parses_sim_absent_and_locked_states);
  RUN_TEST(test_converts_csq_values_and_keeps_unknowns_unknown);
  RUN_TEST(test_validates_ipv4_and_ipv6_addresses);
  RUN_TEST(test_parses_pdp_context_activation_and_address);
  RUN_TEST(test_parses_operator_and_sanitized_system_summary);
  RUN_TEST(test_parses_sim_service_provider_separately_from_serving_operator);
  RUN_TEST(test_backoff_grows_is_capped_and_resets);
  RUN_TEST(test_at_session_retries_only_a_safe_read_after_late_response_quarantine);
  RUN_TEST(test_at_session_enforces_one_active_transaction);
  RUN_TEST(test_at_session_caps_retries_and_reports_timeout);
  RUN_TEST(test_at_session_never_retries_commands_outside_safe_read_whitelist);
  RUN_TEST(test_at_session_does_not_retry_terminal_error_for_safe_read);
  RUN_TEST(test_at_session_reports_communication_lost_when_resync_fails);
  RUN_TEST(test_network_service_reaches_online_after_pdp_activation_and_tolerates_cops_error);
  RUN_TEST(test_network_service_tracks_no_coverage_and_backoff);
  RUN_TEST(test_network_service_marks_sim_absent_unavailable);
  RUN_TEST(test_network_service_never_rewrites_missing_apn_context);
  RUN_TEST(test_network_service_enters_recovery_after_timeout_and_resumes_without_reset);
  RUN_TEST(test_network_service_attaches_packet_domain_only_after_registered);
  RUN_TEST(test_at_session_holds_pdp_activation_transaction_for_late_terminal_response);
  RUN_TEST(test_at_session_expires_uncertain_activation_without_repeating_write);
  RUN_TEST(test_network_service_preserves_confirmed_pdp_during_verification_then_expires_it);
  RUN_TEST(test_network_service_invalidates_confirmed_pdp_on_lte_registration_loss);
  RUN_TEST(test_network_service_invalidates_confirmed_pdp_on_context_deactivation);
  return UNITY_END();
}
