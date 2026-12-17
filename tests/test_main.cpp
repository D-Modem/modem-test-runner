// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// test_main.cpp - the tests of mtr: the JSON code, the test data, the
// CONNECT parser, and the whole harness on two fake modems.
#include "agent.h"
#include "ari.h"
#include "fake_ari.h"
#include "fake_modem.h"
#include "files.h"
#include "json.h"
#include "modem.h"
#include "runner.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

using namespace mtr;

namespace {

int failures = 0;

// Count a failed check, and print it.
void fail(const char *file, int line, const std::string &what)
{
	fprintf(stderr, "%s:%d: FAIL: %s\n", file, line, what.c_str());
	failures++;
}

#define CHECK(c)                                                      \
	do {                                                          \
		if (!(c))                                             \
			fail(__FILE__, __LINE__, #c);                 \
	} while (0)
#define CHECK_EQ(a, b)                                                \
	do {                                                          \
		auto va_ = (a);                                       \
		auto vb_ = (b);                                       \
		if (!(va_ == vb_))                                    \
			fail(__FILE__, __LINE__,                      \
			     std::string(#a " == " #b ": ") + show(va_) + \
				     " != " + show(vb_));             \
	} while (0)

// A value as text, for the failure messages.
std::string show(const std::string &s) { return "'" + s + "'"; }
// A value as text, for the failure messages.
std::string show(long long v) { return std::to_string(v); }
// A value as text, for the failure messages.
std::string show(int v) { return std::to_string(v); }
// A value as text, for the failure messages.
std::string show(size_t v) { return std::to_string(v); }

// The Python harness of D-Modem gives the same stream for the same
// seed: the agents of the two are interchangeable.
void test_pattern()
{
	CHECK_EQ(Pattern(5).take(40),
		 std::string("WU6AiczgmRsJAKlilRpLoYOHWdcaNmiXKlxWQZn1"));
	Pattern p(7), q(7);
	std::string whole = p.take(1000);
	std::string parts = q.take(1);
	parts += q.take(499);
	parts += q.take(500);
	CHECK(whole == parts);
	std::string data = Pattern(1).take(5000);
	bool alnum = true;
	for (char c : data)
		alnum = alnum && ((c >= '0' && c <= '9') ||
				  (c >= 'A' && c <= 'Z') ||
				  (c >= 'a' && c <= 'z'));
	CHECK(alnum);
}

// JSON: parse, change and write.
void test_json()
{
	Json j = Json::parse("{\"a\": [1, 2.5, true, null, \"x\\u00e9\\n\"],"
			     " \"b\": {\"c\": -3}}");
	CHECK_EQ(j.get("a").size(), size_t(5));
	CHECK_EQ(j.get("a")[0].as_int(), 1LL);
	CHECK(j.get("a")[1].as_number() == 2.5);
	CHECK(j.get("a")[2].as_bool());
	CHECK(j.get("a")[3].is_null());
	CHECK_EQ(j.get("a")[4].as_string(), std::string("x\xe9\n"));
	CHECK_EQ(j.get("b").get("c").as_int(), -3LL);
	CHECK(j.get("nothing").is_null());
	std::string text = j.dump();
	CHECK_EQ(text, std::string("{\"a\": [1, 2.5, true, null, "
				   "\"x\\u00e9\\n\"], \"b\": {\"c\": -3}}"));
	CHECK_EQ(Json::parse(j.pretty()).dump(), text);
	Json o;
	o["k"]["deep"] = 7;
	o["list"].push("v");
	CHECK_EQ(o.dump(), std::string("{\"k\": {\"deep\": 7}, \"list\": "
				       "[\"v\"]}"));
	bool threw = false;
	try {
		Json::parse("{\"a\": }");
	} catch (const std::exception &) {
		threw = true;
	}
	CHECK(threw);
	// (the built-in files are valid JSON)
	CHECK_EQ(Json::parse(default_matrix()).get("cases").size(),
		 size_t(14));
	CHECK(Json::parse(default_profiles()).get("conexant-hcf").is_object());
}

// The V.250 and Rockwell reports of a connection.
void test_parse_connect()
{
	Json i = parse_connect({"+MCR: V90", "+MRR: 31200", "+ER: LAPM",
				"+DR: V42B", "CONNECT 50666/V42b"});
	CHECK_EQ(i.get("modulation").as_string(), std::string("V90"));
	CHECK_EQ(i.get("rx_rate").as_int(), 31200LL);
	CHECK_EQ(i.get("protocol").as_string(), std::string("LAPM"));
	CHECK_EQ(i.get("compression").as_string(), std::string("V42B"));
	CHECK_EQ(i.get("connect_rate").as_int(), 50666LL);
	Json r = parse_connect({"CARRIER 48000", "PROTOCOL: LAP-M",
				"COMPRESSION: V.42BIS", "CONNECT 115200"});
	CHECK_EQ(r.get("carrier").as_int(), 48000LL);
	CHECK_EQ(r.get("protocol").as_string(), std::string("LAP-M"));
	CHECK_EQ(r.get("connect_rate").as_int(), 115200LL);
	Json s = parse_connect({"CONNECT 28800/26400"});
	CHECK_EQ(s.get("connect_rate2").as_int(), 26400LL);
}

// The selection of cases with --case and --mode.
void test_select()
{
	Json m = Json::parse(default_matrix());
	CHECK_EQ(select_cases(m, {"v32bis-*"}, {}).size(), size_t(2));
	CHECK_EQ(select_cases(m, {}, {"v90", "k56flex"}).size(), size_t(4));
	CHECK_EQ(select_cases(m, {"v9?-hw-calls"}, {}).size(), size_t(2));
	CHECK(wildcard_match("*", ""));
	CHECK(!wildcard_match("a*b", "ac"));
}

// An agent on a free port that serves one client in a thread.
struct TestAgent {
	std::unique_ptr<Agent> agent;
	sock_t srv;
	std::thread th;

	// Start the agent on port (make_agent()), with token.
	TestAgent(const std::string &port, const std::string &token)
		: agent(make_agent(port, token))
	{
		srv = tcp_listen("127.0.0.1", 0);
		th = std::thread([this] {
			std::string peer;
			sock_t c = tcp_accept(srv, peer);
			agent->serve_client(c, peer);
		});
	}
	// Wait for the client to go.
	~TestAgent()
	{
		th.join();
		sock_close(srv);
	}
	// The address of the agent.
	std::string address() const
	{
		return "127.0.0.1:" + std::to_string(tcp_local_port(srv));
	}
};

// Run "mtr run" with two fake modems.  Return the exit code; results
// gets the results.
int run_fake(const std::vector<std::string> &extra, Json &results,
	     const std::string &out, long rate = 14400,
	     const std::string &mod = "V32B", long drop_every = 0)
{
	FakeModem a(rate, mod, drop_every), b(rate, mod, drop_every);
	FakeModem::connect(a, b);
	int code;
	{
		TestAgent agent(b.address(), "secret");
		std::vector<std::string> args = {
			"--dmodem", a.address(), "--agent", agent.address(),
			"--token", "secret", "--hw-profile", "generic-v250",
			"--dial-dmodem", "100", "--dial-hw", "sip:b@ata",
			"--bytes", "3000", "--pause", "0", "--idle", "3",
			"--out", out};
		args.insert(args.end(), extra.begin(), extra.end());
		std::vector<char *> argv;
		for (auto &s : args)
			argv.push_back(&s[0]);
		code = run_main(int(argv.size()), argv.data());
	}
	results = Json::parse(read_file(path_join(out, "results.json")))
			  .get("results");
	return code;
}

// A call each way connects, and the data arrives without errors.
void test_harness_pass()
{
	Json r;
	int code = run_fake({"--case", "v32bis-*"}, r, "test-out-pass");
	CHECK_EQ(code, 0);
	CHECK_EQ(r.size(), size_t(2));
	CHECK_EQ(r[0].get("verdict").as_string(), std::string("pass"));
	CHECK_EQ(r[1].get("verdict").as_string(), std::string("pass"));
	CHECK_EQ(r[0].get("dmodem").get("info").get("modulation").as_string(),
		 std::string("V32B"));
	CHECK_EQ(r[0].get("dm_to_hw").get("received").as_int(), 3000LL);
	CHECK_EQ(r[0].get("hw_to_dm").get("errors").as_int(), 0LL);
	CHECK_EQ(r[0].get("diag").get("hw")[0].get("cmd").as_string(),
		 std::string("AT&V1"));
	std::string summary =
		read_file(path_join("test-out-pass", "summary.md"));
	CHECK(summary.find("2 of 2 runs passed") != std::string::npos);
	read_file(path_join("test-out-pass", "v32bis-dm-calls-1.log"));
}

// A bad line fails the case.  A mode that the profile does not have is
// skipped.
void test_harness_errors()
{
	Json r;
	int code = run_fake({"--case", "v22bis-hw-calls", "--case",
			     "k56flex-hw-calls"},
			    r, "test-out-errors", 2400, "V22B", 500);
	CHECK_EQ(code, 1);
	CHECK_EQ(r.size(), size_t(2));
	for (const auto &x : r.items()) {
		std::string name = x.get("case").as_string();
		if (name == "k56flex-hw-calls")
			CHECK_EQ(x.get("verdict").as_string(),
				 std::string("skipped"));
		else {
			CHECK_EQ(x.get("verdict").as_string(),
				 std::string("fail"));
			// (the matrix sends 8000 bytes in v22bis: one bad
			// byte in 500)
			CHECK_EQ(x.get("dm_to_hw").get("received").as_int(),
				 8000LL);
			CHECK_EQ(x.get("dm_to_hw").get("errors").as_int(), 16LL);
		}
	}
}

// A connection at a different modulation fails the case.
void test_harness_modulation()
{
	Json r;
	int code = run_fake({"--case", "v34-hw-calls"}, r, "test-out-mod");
	CHECK_EQ(code, 1);
	CHECK(r[0].get("reason").as_string().find("modulation V32B") !=
	      std::string::npos);
}

// The header of a call of dmodem-ari.
void test_ari_header()
{
	Json i = parse_ari_header({"DMODEM_PROFILE=menu",
				   "DMODEM_RATE=33600/31200",
				   "DMODEM_MODULATION=V32bis",
				   "DMODEM_PROTOCOL=LAPM",
				   "DMODEM_COMPRESSION=V42bis", "junk"});
	CHECK_EQ(i.get("modulation").as_string(), std::string("V32B"));
	CHECK_EQ(i.get("tx_rate").as_int(), 33600LL);
	CHECK_EQ(i.get("rx_rate").as_int(), 31200LL);
	CHECK_EQ(i.get("connect_rate").as_int(), 31200LL);
	CHECK_EQ(i.get("connect").as_string(), std::string("CONNECT 31200"));
	CHECK_EQ(i.get("protocol").as_string(), std::string("LAPM"));
	CHECK_EQ(i.get("compression").as_string(), std::string("V42BIS"));
	CHECK_EQ(i.get("header").get("DMODEM_PROFILE").as_string(),
		 std::string("menu"));
	CHECK_EQ(i.get("header").size(), size_t(5));
	CHECK_EQ(parse_ari_header({"DMODEM_MODULATION=K56Flex"})
			 .get("modulation").as_string(),
		 std::string("K56"));
	Json one = parse_ari_header({"DMODEM_RATE=14400"});
	CHECK_EQ(one.get("tx_rate").as_int(), 14400LL);
	CHECK_EQ(one.get("connect_rate").as_int(), 14400LL);
	CHECK(!parse_ari_header({}).has("connect"));
}

// A free TCP port of 127.0.0.1.
int free_port()
{
	sock_t s = tcp_listen("127.0.0.1", 0);
	int p = tcp_local_port(s);
	sock_close(s);
	return p;
}

// Run "mtr run" with a fake dmodem-ari as the D-Modem end: in this
// process (ari://), or behind an agent (remote true).  call is the
// address of the calls ("" for a free TCP port).  Return the exit
// code; results gets the results.
int run_fake_ari(bool remote, Json &results, const std::string &out,
		 std::string call = std::string())
{
	FakeModem a(14400, "V32B"), b(14400, "V32B");
	FakeModem::connect(a, b);
	if (call.empty())
		call = "127.0.0.1:" + std::to_string(free_port());
	FakeAri ari(a.address(), call,
		    {"DMODEM_PROFILE=mtr", "DMODEM_RATE=14400/14400",
		     "DMODEM_MODULATION=V32bis", "DMODEM_PROTOCOL=LAPM",
		     "DMODEM_COMPRESSION=NONE"});
	int code;
	{
		TestAgent agent(b.address(), "secret");
		std::unique_ptr<TestAgent> dm_agent;
		std::vector<std::string> args = {
			"--agent", agent.address(), "--token", "secret",
			"--hw-profile", "generic-v250", "--dial-dmodem", "100",
			"--case", "v32bis-*", "--bytes", "3000", "--pause",
			"0", "--idle", "3", "--out", out};
		if (remote) {
			dm_agent.reset(new TestAgent("ari://" + call, "secret"));
			args.push_back("--dmodem-agent");
			args.push_back(dm_agent->address());
			args.push_back("--dmodem-profile");
			args.push_back("dmodem-ari");
		} else {
			args.push_back("--dmodem");
			args.push_back("ari://" + call);
		}
		std::vector<char *> argv;
		for (auto &s : args)
			argv.push_back(&s[0]);
		code = run_main(int(argv.size()), argv.data());
	}
	results = Json::parse(read_file(path_join(out, "results.json")))
			  .get("results");
	return code;
}

// Check the results of run_fake_ari(): the call of the physical modem
// passes, and the call of D-Modem is skipped.
void check_ari_results(int code, const Json &r)
{
	CHECK_EQ(code, 0);
	CHECK_EQ(r.size(), size_t(2));
	for (const auto &x : r.items()) {
		std::string name = x.get("case").as_string();
		if (name == "v32bis-dm-calls") {
			CHECK_EQ(x.get("verdict").as_string(),
				 std::string("skipped"));
			continue;
		}
		CHECK_EQ(x.get("verdict").as_string(), std::string("pass"));
		const Json &info = x.get("dmodem").get("info");
		CHECK_EQ(info.get("modulation").as_string(), std::string("V32B"));
		CHECK_EQ(info.get("header").get("DMODEM_PROFILE").as_string(),
			 std::string("mtr"));
		CHECK_EQ(x.get("dm_to_hw").get("received").as_int(), 3000LL);
		CHECK_EQ(x.get("hw_to_dm").get("received").as_int(), 3000LL);
		CHECK_EQ(x.get("hw_to_dm").get("errors").as_int(), 0LL);
		CHECK_EQ(x.get("diag").get("dmodem").size(), size_t(0));
	}
}

// dmodem-ari in this process (--dmodem ari://) answers the physical
// modem.  D-Modem cannot dial: that case is skipped.
void test_harness_ari()
{
	Json r;
	int code = run_fake_ari(false, r, "test-out-ari");
	check_ari_results(code, r);
	std::string log =
		read_file(path_join("test-out-ari", "v32bis-hw-calls-1.log"));
	CHECK(log.find("DMODEM_MODULATION=V32bis") != std::string::npos);
}

// dmodem-ari behind "mtr agent --port ari://..." (--dmodem-agent).
void test_harness_ari_agent()
{
	Json r;
	int code = run_fake_ari(true, r, "test-out-ari-agent");
	check_ari_results(code, r);
}

#ifndef _WIN32
// dmodem-ari sends its calls to a Unix socket (mode = unix).
void test_harness_ari_unix()
{
	std::string path = "test-ari-" + std::to_string(free_port()) + ".sock";
	char cwd[512];
	if (getcwd(cwd, sizeof cwd))
		path = std::string(cwd) + "/" + path;
	Json r;
	int code = run_fake_ari(false, r, "test-out-ari-unix", path);
	check_ari_results(code, r);
	// (the end removes its socket file)
	CHECK(access(path.c_str(), F_OK) != 0);
}
#endif

// The agent refuses a client with a wrong token.
void test_wrong_token()
{
	FakeModem b;
	TestAgent agent(b.address(), "secret");
	bool threw = false;
	try {
		RemoteEnd end(agent.address(), "hw", "wrong");
	} catch (const std::runtime_error &err) {
		threw = strstr(err.what(), "wrong token") != nullptr;
	}
	CHECK(threw);
}

} // namespace

// Run all the tests.  Return 1 if a test failed.
int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	net_init();
	struct {
		const char *name;
		void (*fn)();
	} tests[] = {
		{"pattern", test_pattern},
		{"json", test_json},
		{"parse_connect", test_parse_connect},
		{"select", test_select},
		{"wrong_token", test_wrong_token},
		{"harness_pass", test_harness_pass},
		{"harness_errors", test_harness_errors},
		{"harness_modulation", test_harness_modulation},
		{"ari_header", test_ari_header},
		{"harness_ari", test_harness_ari},
		{"harness_ari_agent", test_harness_ari_agent},
#ifndef _WIN32
		{"harness_ari_unix", test_harness_ari_unix},
#endif
	};
	for (auto &t : tests) {
		int before = failures;
		printf("== %s\n", t.name);
		t.fn();
		printf("%s %s\n", failures == before ? "ok" : "FAILED", t.name);
	}
	printf("%d failures\n", failures);
	return failures ? 1 : 0;
}
