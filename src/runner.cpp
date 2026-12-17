// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// runner.cpp - the test runner (runner.h).
#include "runner.h"

#include "ari.h"
#include "files.h"
#include "options.h"
#include "version.h"

#include <cmath>
#include <cstdio>
#include <ctime>
#include <exception>
#include <functional>
#include <stdexcept>
#include <thread>

namespace mtr {

namespace {

// A function that runs in a thread, and its result.
class Job {
public:
	// Start fn in a thread.
	explicit Job(std::function<Json()> fn)
	{
		th_ = std::thread([this, fn] {
			try {
				result_ = fn();
			} catch (...) {
				err_ = std::current_exception();
			}
		});
	}
	// Wait for the thread, if wait() was not called.
	~Job()
	{
		if (th_.joinable())
			th_.join();
	}
	// Wait for the thread, and give its result (or throw its error).
	Json wait()
	{
		th_.join();
		if (err_)
			std::rethrow_exception(err_);
		return result_;
	}

private:
	std::thread th_;
	Json result_;
	std::exception_ptr err_;
};

// The local time as text, with the strftime format fmt.
std::string local_time(const char *fmt)
{
	time_t t = time(nullptr);
	struct tm *tm = localtime(&t);
	char buf[64];
	strftime(buf, sizeof buf, fmt, tm);
	return buf;
}

// The final line of an end of res, or "".
std::string final_of(const Json &res, const char *name)
{
	return res.get(name).get("final").as_string();
}

// True if s starts with p.
bool starts(const std::string &s, const char *p)
{
	return s.compare(0, std::string(p).size(), p) == 0;
}

// The text in upper case.
std::string upper(std::string s)
{
	for (auto &c : s)
		if (c >= 'a' && c <= 'z')
			c = char(c - 'a' + 'A');
	return s;
}

} // namespace

// Use the port port_spec.
LocalEnd::LocalEnd(const std::string &port_spec, const std::string &name,
		   Modem::LogFn log)
	: agent_(make_agent(port_spec)), name_(name)
{
	agent_->set_name(name);
	agent_->set_log(log);
	agent_->start();
}

// Obey the request op with the arguments args.
Json LocalEnd::call(const std::string &op, Json args)
{
	args["op"] = op;
	Json r = agent_->reply_to(args, true);
	if (!r.get("ok").as_bool())
		throw std::runtime_error(name_ + ": " + op + ": " +
					 r.get("error").as_string());
	return r;
}

// Connect to the agent at address and send hello.
RemoteEnd::RemoteEnd(const std::string &address, const std::string &name,
		     const std::string &token)
	: name_(name)
{
	std::string host;
	int port = 0;
	split_host_port(address, "127.0.0.1", host, port);
	s_ = tcp_connect(host, port, 15);
	Json a = Json::object();
	if (!token.empty())
		a["token"] = token;
	try {
		hello_ = call("hello", a);
	} catch (...) {
		sock_close(s_);
		s_ = bad_sock;
		throw;
	}
}

// Close the connection.
RemoteEnd::~RemoteEnd()
{
	sock_close(s_);
}

// Send the request op and wait for the reply.
Json RemoteEnd::call(const std::string &op, Json args)
{
	args["op"] = op;
	args["id"] = next_id_++;
	std::string out = args.dump() + "\n";
	sock_send_all(s_, out.data(), out.size());
	std::string line;
	if (!sock_read_line(s_, buf_, line))
		throw std::runtime_error(name_ +
					 ": the agent closed the connection");
	Json r = Json::parse(line);
	if (!r.get("ok").as_bool())
		throw std::runtime_error(name_ + ": " + op + ": " +
					 r.get("error").as_string());
	return r;
}

// Keep the two ends, their profiles and the settings.
Runner::Runner(End &dm, End &hw, Json dm_profile, Json hw_profile,
	       RunSettings settings)
	: dm_(dm), hw_(hw), dm_profile_(std::move(dm_profile)),
	  hw_profile_(std::move(hw_profile)), s_(std::move(settings))
{
}

// Send the probe commands of each profile.
Json Runner::probe()
{
	Json out = Json::object();
	struct {
		const char *name;
		End *end;
		const Json *profile;
	} ends[] = {{"dmodem", &dm_, &dm_profile_}, {"hw", &hw_, &hw_profile_}};
	for (auto &e : ends) {
		Json answers = Json::array();
		if (!profile_has_at(*e.profile)) {
			out[e.name] = answers;
			continue;
		}
		Json cmds = e.profile->get("probe");
		if (!cmds.is_array())
			cmds = Json(std::vector<std::string>{"ATI0", "ATI3",
							     "AT+GMR"});
		for (const auto &cmd : cmds.items()) {
			Json a = Json::object();
			a["cmd"] = cmd.as_string();
			a["timeout"] = 5;
			Json r = e.end->call("at", a);
			Json one = Json::object();
			one["cmd"] = cmd.as_string();
			one["final"] = r.get("final");
			one["lines"] = r.get("lines");
			answers.push(one);
		}
		out[e.name] = answers;
	}
	return out;
}

// Make sure that the modem is in command mode.
void Runner::make_ready(End &end, const Json &profile)
{
	if (!profile_has_at(profile)) {
		// (no command mode: end a call that stayed open)
		end.call("hangup");
		return;
	}
	end.call("flush");
	Json a = Json::object();
	a["cmd"] = "AT";
	a["timeout"] = 3;
	if (end.call("at", a).get("final").as_string() == "OK")
		return;
	// (a modem can stay in a call after an earlier run stopped)
	end.call("hangup");
	end.call("at", a);
}

// Send the init commands, the commands of mode and the extra commands.
Json Runner::setup(End &end, const Json &profile, const std::string &mode,
		   const Json &extra)
{
	Json failed = Json::array();
	if (!profile_has_at(profile))
		return failed;
	std::vector<std::string> cmds;
	for (const auto &c : profile.get("init").items())
		cmds.push_back(c.as_string());
	for (const auto &c : profile.get("modes").get(mode).items())
		cmds.push_back(c.as_string());
	for (const auto &c : extra.items())
		cmds.push_back(c.as_string());
	for (const auto &cmd : cmds) {
		Json a = Json::object();
		a["cmd"] = cmd;
		a["timeout"] = 5;
		std::string f = end.call("at", a).get("final").as_string();
		if (f != "OK")
			failed.push(cmd + " -> " + f);
	}
	return failed;
}

// Send count bytes from sender to receiver.
Json Runner::transfer(End &sender, End &receiver, unsigned long seed,
		      long count, long rate)
{
	double expect = double(count) * 10.0 / double(rate > 0 ? rate : 2400);
	Json ra = Json::object();
	ra["seed"] = (unsigned long long)seed;
	ra["count"] = count;
	ra["timeout"] = expect * 2 + 30;
	ra["idle"] = s_.idle;
	Job recv([&receiver, ra] { return receiver.call("recv", ra); });
	sleep_seconds(0.2);
	Json sa = Json::object();
	sa["seed"] = (unsigned long long)seed;
	sa["count"] = count;
	sender.call("send", sa);
	Json r = recv.wait();
	r.erase("ok");
	r.erase("id");
	double secs = r.get("seconds").as_number();
	long long got = r.get("received").as_int();
	if (secs > 0)
		r["bps"] = (long long)std::llround(double(got) * 8 / secs);
	r["ok"] = got == count && r.get("errors").as_int() == 0;
	return r;
}

// The number of bytes of the case.
long Runner::case_bytes(const Json &c) const
{
	return long(c.get("bytes").as_int(s_.bytes));
}

// Send the test data in the two directions.
void Runner::data_phase(Json &res, const Json &c)
{
	long count = case_bytes(c);
	if (count <= 0)
		return;
	long rate = 0;
	for (const char *n : {"dmodem", "hw"}) {
		long r = long(res.get(n).get("info").get("connect_rate").as_int());
		if (r > 0 && (rate == 0 || r < rate))
			rate = r;
	}
	unsigned long seed = (unsigned long)(time(nullptr) & 0xFFFF);
	res["dm_to_hw"] = transfer(dm_, hw_, seed, count, rate);
	res["hw_to_dm"] = transfer(hw_, dm_, seed + 1, count, rate);
}

// Stop the call on the two ends.  D-Modem stops first.
void Runner::stop_call(Json &res)
{
	Json h = Json::object();
	h["dmodem"] = dm_.call("hangup").get("final");
	h["hw"] = hw_.call("hangup").get("final");
	res["hangup"] = h;
}

// Read the call statistics of the two ends.
void Runner::diagnostics(Json &res)
{
	Json d = Json::object();
	struct {
		const char *name;
		End *end;
		const Json *profile;
	} ends[] = {{"dmodem", &dm_, &dm_profile_}, {"hw", &hw_, &hw_profile_}};
	for (auto &e : ends) {
		Json out = Json::array();
		if (!profile_has_at(*e.profile)) {
			d[e.name] = out;
			continue;
		}
		for (const auto &cmd : e.profile->get("diag").items()) {
			Json a = Json::object();
			a["cmd"] = cmd.as_string();
			a["timeout"] = 10;
			Json r = e.end->call("at", a);
			Json one = Json::object();
			one["cmd"] = cmd.as_string();
			one["final"] = r.get("final");
			one["lines"] = r.get("lines");
			out.push(one);
		}
		d[e.name] = out;
	}
	res["diag"] = d;
}

// Return "pass" or "fail", and put the reasons in res.
std::string Runner::verdict(Json &res, const Json &c, bool connected)
{
	std::vector<std::string> reasons;
	if (!connected)
		reasons.push_back("no connection (dmodem " +
				  final_of(res, "dmodem") + ", hw " +
				  final_of(res, "hw") + ")");
	const Json &expect = c.get("expect");
	std::vector<std::string> mods;
	for (const auto &m : expect.get("modulation").items())
		mods.push_back(upper(m.as_string()));
	if (connected && !mods.empty()) {
		std::vector<std::string> seen;
		for (const char *n : {"dmodem", "hw"}) {
			std::string m = res.get(n).get("info").get("modulation")
						.as_string();
			if (!m.empty())
				seen.push_back(m);
		}
		bool any = false;
		for (const auto &s : seen)
			for (const auto &m : mods)
				any = any || s == m;
		if (!seen.empty() && !any) {
			std::string a, b;
			for (const auto &s : seen)
				a += (a.empty() ? "" : "/") + s;
			for (const auto &m : mods)
				b += (b.empty() ? "" : "/") + m;
			reasons.push_back("modulation " + a + ", expected " + b);
		}
	}
	for (const char *key : {"dm_to_hw", "hw_to_dm"}) {
		const Json &d = res.get(key);
		if (d.is_object() && !d.get("ok").as_bool()) {
			char buf[160];
			snprintf(buf, sizeof buf,
				 "%s: %lld of %ld bytes, %lld errors (%s)", key,
				 d.get("received").as_int(), case_bytes(c),
				 d.get("errors").as_int(),
				 d.get("status").as_string().c_str());
			reasons.push_back(buf);
		}
	}
	long long low = expect.get("min_rate").as_int(0);
	if (connected && low > 0) {
		long long rate = res.get("dmodem").get("info")
					 .get("connect_rate").as_int(0);
		if (rate > 0 && rate < low) {
			char buf[96];
			snprintf(buf, sizeof buf,
				 "CONNECT %lld, expected %lld or more", rate,
				 low);
			reasons.push_back(buf);
		}
	}
	if (reasons.empty())
		return "pass";
	std::string all;
	for (const auto &r : reasons)
		all += (all.empty() ? "" : "; ") + r;
	res["reason"] = all;
	return "fail";
}

// Run one case.  Return its result.
Json Runner::run_case(const Json &c, int run)
{
	std::string mode = c.get("mode").as_string();
	std::string caller = c.get("caller").as_string("hw");
	Json res = Json::object();
	res["case"] = c.get("name");
	res["run"] = run;
	res["mode"] = mode;
	res["caller"] = caller;
	res["start"] = local_time("%Y-%m-%d %H:%M:%S");
	struct {
		const char *name;
		End *end;
		const Json *profile;
	} ends[] = {{"dmodem", &dm_, &dm_profile_}, {"hw", &hw_, &hw_profile_}};
	for (auto &e : ends) {
		if (!e.profile->get("modes").get(mode).is_array()) {
			res["verdict"] = "skipped";
			res["reason"] = std::string("the ") + e.name +
					" profile has no mode " + mode;
			return res;
		}
		bool dials = (caller == "hw") == (std::string(e.name) == "hw");
		if (dials && !profile_has_at(*e.profile)) {
			res["verdict"] = "skipped";
			res["reason"] = std::string("the ") + e.name +
					" profile cannot dial (no AT command "
					"port)";
			return res;
		}
	}
	try {
		for (auto &e : ends) {
			make_ready(*e.end, *e.profile);
			Json bad = setup(*e.end, *e.profile, mode,
					 c.get(std::string(e.name) + "_extra"));
			if (bad.size())
				res["setup_errors"][e.name] = bad;
		}
		End *answerer, *dialer;
		std::string dial_cmd, ans_cmd;
		const char *ans_name, *dial_name;
		if (caller == "hw") {
			answerer = &dm_;
			dialer = &hw_;
			dial_cmd = hw_profile_.get("dial").as_string("ATDT") +
				   s_.dial_dmodem;
			ans_cmd = dm_profile_.get("answer").as_string("ATA");
			ans_name = "dmodem";
			dial_name = "hw";
		} else {
			answerer = &hw_;
			dialer = &dm_;
			dial_cmd = dm_profile_.get("dial").as_string("ATD") +
				   s_.dial_hw;
			ans_cmd = hw_profile_.get("answer").as_string("ATA");
			ans_name = "hw";
			dial_name = "dmodem";
		}
		Json aa = Json::object();
		aa["timeout"] = s_.dial_timeout;
		aa["cmd"] = ans_cmd;
		Job answer([answerer, aa] { return answerer->call("answer", aa); });
		sleep_seconds(0.5);
		double t0 = now();
		Json da = Json::object();
		da["cmd"] = dial_cmd;
		da["timeout"] = s_.dial_timeout;
		Json dialed = dialer->call("dial", da);
		Json answered = answer.wait();
		res["connect_seconds"] = std::round((now() - t0) * 10) / 10;
		Json a = Json::object(), d = Json::object();
		a["final"] = answered.get("final");
		a["info"] = answered.get("info");
		d["final"] = dialed.get("final");
		d["info"] = dialed.get("info");
		res[ans_name] = a;
		res[dial_name] = d;
		bool connected =
			starts(answered.get("final").as_string(), "CONNECT") &&
			starts(dialed.get("final").as_string(), "CONNECT");
		if (connected)
			data_phase(res, c);
		stop_call(res);
		diagnostics(res);
		res["verdict"] = verdict(res, c, connected);
	} catch (const std::exception &e) {
		res["verdict"] = "error";
		res["reason"] = e.what();
		try {
			stop_call(res);
		} catch (const std::exception &) {
			// (the first error is the report)
		}
	}
	return res;
}

// True if text matches the pattern (* and ?).
bool wildcard_match(const char *p, const char *t)
{
	if (!*p)
		return !*t;
	if (*p == '*')
		return wildcard_match(p + 1, t) || (*t && wildcard_match(p, t + 1));
	if (*t && (*p == '?' || *p == *t))
		return wildcard_match(p + 1, t + 1);
	return false;
}

// The cases of the matrix that the names and the modes select.
Json select_cases(const Json &matrix, const std::vector<std::string> &names,
		  const std::vector<std::string> &modes)
{
	Json out = Json::array();
	for (const auto &c : matrix.get("cases").items()) {
		bool ok = names.empty();
		for (const auto &n : names)
			ok = ok || wildcard_match(n.c_str(),
						  c.get("name").as_string().c_str());
		bool mok = modes.empty();
		for (const auto &m : modes)
			mok = mok || c.get("mode").as_string() == m;
		if (ok && mok)
			out.push(c);
	}
	return out;
}

// The summary table of the results, as Markdown.
std::string summary_markdown(const Json &results, const Json &meta)
{
	std::string out = "# D-Modem hardware test\n\n";
	for (const char *k : {"date", "dmodem", "hw", "hw_profile"})
		out += std::string("- ") + k + ": " + meta.get(k).as_string() +
		       "\n";
	out += "\n| Case | Run | Result | Modulation | D-Modem | Modem |"
	       " D-Modem to modem | Modem to D-Modem | Notes |\n"
	       "|---|---|---|---|---|---|---|---|---|\n";
	int passed = 0;
	for (const auto &r : results.items()) {
		auto side = [&](const char *n) {
			const Json &s = r.get(n);
			if (!s.is_object())
				return std::string();
			return s.get("info").get("connect").as_string(
				s.get("final").as_string());
		};
		auto data = [&](const char *k) {
			const Json &d = r.get(k);
			if (!d.is_object())
				return std::string();
			char buf[96];
			snprintf(buf, sizeof buf, "%lld B, %lld err",
				 d.get("received").as_int(),
				 d.get("errors").as_int());
			std::string t = buf;
			if (d.get("bps").as_int() > 0) {
				snprintf(buf, sizeof buf, ", %lld bit/s",
					 d.get("bps").as_int());
				t += buf;
			}
			return t;
		};
		std::string mods;
		for (const char *n : {"dmodem", "hw"}) {
			std::string m = r.get(n).get("info").get("modulation")
						.as_string();
			if (!m.empty())
				mods += (mods.empty() ? "" : "/") + m;
		}
		std::string reason = r.get("reason").as_string();
		for (auto &ch : reason)
			if (ch == '|')
				ch = '/';
		char run[16];
		snprintf(run, sizeof run, "%lld", r.get("run").as_int());
		out += "| " + r.get("case").as_string() + " | " + run + " | " +
		       r.get("verdict").as_string() + " | " + mods + " | " +
		       side("dmodem") + " | " + side("hw") + " | " +
		       data("dm_to_hw") + " | " + data("hw_to_dm") + " | " +
		       reason + " |\n";
		if (r.get("verdict").as_string() == "pass")
			passed++;
	}
	char buf[64];
	snprintf(buf, sizeof buf, "\n%d of %lu runs passed.\n", passed,
		 (unsigned long)results.size());
	out += buf;
	return out;
}

namespace {

// Write the transcripts of the two ends to path.
void write_transcripts(const std::string &path, End &dm, End &hw)
{
	std::string text;
	for (auto e : {std::make_pair("dmodem", &dm), std::make_pair("hw", &hw)}) {
		text += std::string("== ") + e.first + "\n";
		Json r = e.second->call("transcript");
		for (const auto &l : r.get("lines").items())
			text += l.as_string() + "\n";
	}
	write_file(path, text);
}

// Load a JSON file, or the built-in text if path is empty.
Json load_json(const std::string &path, const char *builtin)
{
	return Json::parse(path.empty() ? std::string(builtin)
					: read_file(path));
}

} // namespace

// The built-in or given profiles and matrix of cfg.
void load_files(const RunConfig &cfg, Json &profiles, Json &matrix)
{
	profiles = load_json(cfg.profiles_path, default_profiles());
	matrix = load_json(cfg.matrix_path, default_matrix());
}

// True if the profile has an AT command port.
bool profile_has_at(const Json &profile)
{
	const Json &at = profile.get("at");
	return at.is_null() || at.as_bool();
}

// The name of the D-Modem profile of cfg.
std::string dmodem_profile_name(const RunConfig &cfg)
{
	if (cfg.dmodem_profile == "dmodem" &&
	    cfg.dmodem.compare(0, 6, "ari://") == 0)
		return "dmodem-ari";
	return cfg.dmodem_profile;
}

// Check cfg against the selected cases and the profiles.
std::string check_config(const RunConfig &cfg, const Json &profiles,
			 const Json &cases)
{
	if (cfg.dmodem.empty() == cfg.dmodem_agent.empty() ||
	    cfg.agent.empty() == cfg.hw_port.empty())
		return "give the D-Modem port or the D-Modem agent, and the "
		       "agent or the port of the physical modem";
	std::string dm_name = dmodem_profile_name(cfg);
	for (const auto &p : {dm_name, cfg.hw_profile})
		if (!profiles.get(p).is_object())
			return "no profile " + p;
	bool dm_at = profile_has_at(profiles.get(dm_name));
	if (!dm_at && cfg.probe)
		return "the profile " + dm_name + " has no AT command port to "
		       "probe";
	if (dm_at && cfg.dmodem.compare(0, 6, "ari://") == 0)
		return "an ari:// end has no AT command port: use a profile "
		       "with \"at\": false (dmodem-ari)";
	if (!cfg.probe)
		for (const auto &c : cases.items()) {
			std::string caller = c.get("caller").as_string("hw");
			if (caller == "hw" && cfg.settings.dial_dmodem.empty())
				return "give the number that the physical modem "
				       "dials (--dial-dmodem)";
			// (with no AT port, D-Modem cannot dial: the case
			// is skipped)
			if (caller != "hw" && dm_at &&
			    cfg.settings.dial_hw.empty())
				return "give the number or SIP URI that D-Modem "
				       "dials (--dial-hw)";
		}
	return std::string();
}

// Run the selected cases of cfg (or the probe).
int run_matrix(const RunConfig &cfg, const RunEvents &ev)
{
	auto say = [&](const std::string &t) {
		if (ev.log)
			ev.log(t);
	};
	Json profiles, matrix;
	try {
		load_files(cfg, profiles, matrix);
	} catch (const std::exception &e) {
		say(std::string("error: ") + e.what());
		return 2;
	}
	Json cases = select_cases(matrix, cfg.cases, cfg.modes);
	std::string bad = check_config(cfg, profiles, cases);
	if (!bad.empty()) {
		say("error: " + bad);
		return 2;
	}
	std::string dm_name = dmodem_profile_name(cfg);
	std::unique_ptr<End> dm, hw;
	try {
		if (!cfg.dmodem_agent.empty()) {
			RemoteEnd *r = new RemoteEnd(cfg.dmodem_agent, "dmodem",
						     cfg.token);
			dm.reset(r);
			bool ari = r->hello().get("end").as_string() ==
				   "dmodem-ari";
			if (ari && profile_has_at(profiles.get(dm_name)))
				throw std::runtime_error(
					"the D-Modem agent is a dmodem-ari end: "
					"use a profile with \"at\": false");
			if (!ari && !profile_has_at(profiles.get(dm_name)))
				throw std::runtime_error(
					"the profile " + dm_name + " has "
					"\"at\": false, but the D-Modem agent "
					"is not a dmodem-ari end");
		} else {
			dm.reset(new LocalEnd(cfg.dmodem, "dmodem",
					      ev.transcript));
		}
		if (!cfg.agent.empty())
			hw.reset(new RemoteEnd(cfg.agent, "hw", cfg.token));
		else
			hw.reset(new LocalEnd(cfg.hw_port, "hw", ev.transcript));
	} catch (const std::exception &e) {
		say(std::string("error: ") + e.what());
		return 1;
	}
	Runner runner(*dm, *hw, profiles.get(dm_name),
		      profiles.get(cfg.hw_profile), cfg.settings);

	std::string out = cfg.out;
	if (out.empty())
		out = local_time("mtr-%Y%m%d-%H%M%S");
	if (!make_dirs(out)) {
		say("error: cannot make the folder " + out);
		return 1;
	}
	Json meta = Json::object();
	meta["date"] = local_time("%Y-%m-%d %H:%M:%S");
	meta["program"] = std::string("modem-test-runner ") + MTR_VERSION;
	meta["dmodem"] = cfg.dmodem.empty() ? cfg.dmodem_agent : cfg.dmodem;
	meta["dmodem_profile"] = dm_name;
	meta["hw"] = cfg.agent.empty() ? cfg.hw_port : cfg.agent;
	meta["hw_profile"] = cfg.hw_profile;

	try {
		if (cfg.probe) {
			Json r = runner.probe();
			write_file(path_join(out, "probe.json"), r.pretty());
			for (const auto &m : r.members())
				for (const auto &a : m.second.items()) {
					std::string lines;
					for (const auto &l : a.get("lines").items())
						lines += (lines.empty() ? "" : " | ") +
							 l.as_string();
					say(m.first + " " + a.get("cmd").as_string() +
					    ": " + lines + " " +
					    a.get("final").as_string());
				}
			say("probe.json is in " + out);
			return 0;
		}
		Json results = Json::array();
		long repeat = cfg.repeat > 0 ? cfg.repeat : 1;
		bool stopped = false;
		for (const auto &c : cases.items()) {
			for (long run = 1; run <= repeat; run++) {
				if (ev.stop && ev.stop()) {
					stopped = true;
					break;
				}
				std::string name = c.get("name").as_string();
				say(name + " run " + std::to_string(run) + " ...");
				if (ev.case_start)
					ev.case_start(c, int(run));
				Json r = runner.run_case(c, int(run));
				results.push(r);
				char fn[256];
				snprintf(fn, sizeof fn, "%s-%ld.log", name.c_str(),
					 run);
				write_transcripts(path_join(out, fn), *dm, *hw);
				say("  " + r.get("verdict").as_string() + " " +
				    r.get("reason").as_string());
				if (ev.case_done)
					ev.case_done(r);
				Json all = Json::object();
				all["meta"] = meta;
				all["results"] = results;
				write_file(path_join(out, "results.json"),
					   all.pretty());
				if (r.get("verdict").as_string() != "skipped")
					sleep_seconds(cfg.settings.pause);
			}
			if (stopped)
				break;
		}
		std::string text = summary_markdown(results, meta);
		write_file(path_join(out, "summary.md"), text);
		if (stopped)
			say("stopped");
		if (ev.summary)
			ev.summary(text, out);
		for (const auto &r : results.items()) {
			std::string v = r.get("verdict").as_string();
			if (v == "fail" || v == "error")
				return 1;
		}
		return stopped ? 1 : 0;
	} catch (const std::exception &e) {
		say(std::string("error: ") + e.what());
		return 1;
	}
}

// The "run" command.
int run_main(int argc, char **argv)
{
	Options opt("mtr run",
		    "Run the test matrix: D-Modem (dmodemd's pty) against a "
		    "physical modem (through 'mtr agent', or on a port of this "
		    "machine).");
	opt.add("dmodem", "", "the pty of dmodemd (/dev/ttyDM0), a COM "
			      "port or tcp://host:port; or ari://host:port, "
			      "where dmodem-ari sends its calls");
	opt.add("dmodem-agent", "", "host:port of 'mtr agent' for D-Modem "
				    "(instead of --dmodem)");
	opt.add("agent", "", "host:port of 'mtr agent'");
	opt.add("hw-port", "", "the serial port of a physical modem on this "
			       "machine (instead of --agent)");
	opt.add("token", "", "the --token of the agent");
	opt.add("hw-profile", "conexant-hcf", "the profile of the physical "
					      "modem");
	opt.add("dmodem-profile", "dmodem", "the profile of D-Modem");
	opt.add("profiles", "", "a profiles file (default: the built-in "
				"profiles; 'mtr defaults' writes them)");
	opt.add("matrix", "", "a matrix file (default: the built-in matrix)");
	opt.add("dial-dmodem", "", "the number that the physical modem dials "
				   "to get to D-Modem");
	opt.add("dial-hw", "", "the number or SIP URI that D-Modem dials to "
			       "get to the physical modem");
	opt.add_list("case", "run only the cases with this name (* and ? "
			     "are permitted)");
	opt.add_list("mode", "run only the cases of this mode (v92, v90, "
			     "k56flex, v34, ...)");
	opt.add("repeat", "1", "run each case this number of times");
	opt.add("bytes", "20000", "test data in each direction");
	opt.add("dial-timeout", "90", "seconds for the call to connect");
	opt.add("idle", "20", "stop the data test after this number of "
			      "seconds with no data");
	opt.add("pause", "5", "seconds between two calls");
	opt.add("out", "", "the output folder (default "
			   "mtr-<date>-<time>)");
	opt.flag("list", 0, "print the selected cases, and stop");
	opt.flag("probe", 0, "send the identification commands to the two "
			     "modems, write probe.json, and stop");
	opt.flag("verbose", 'v', "print the transcripts on the console");
	if (!opt.parse(argc, argv))
		return opt.exit_code();

	RunConfig cfg;
	cfg.dmodem = opt.get("dmodem");
	cfg.dmodem_agent = opt.get("dmodem-agent");
	cfg.agent = opt.get("agent");
	cfg.hw_port = opt.get("hw-port");
	cfg.token = opt.get("token");
	cfg.hw_profile = opt.get("hw-profile");
	cfg.dmodem_profile = opt.get("dmodem-profile");
	cfg.profiles_path = opt.get("profiles");
	cfg.matrix_path = opt.get("matrix");
	cfg.cases = opt.get_list("case");
	cfg.modes = opt.get_list("mode");
	cfg.repeat = long(opt.get_number("repeat"));
	cfg.out = opt.get("out");
	cfg.probe = opt.is_set("probe");
	cfg.settings.dial_dmodem = opt.get("dial-dmodem");
	cfg.settings.dial_hw = opt.get("dial-hw");
	cfg.settings.bytes = long(opt.get_number("bytes"));
	cfg.settings.dial_timeout = opt.get_number("dial-timeout");
	cfg.settings.idle = opt.get_number("idle");
	cfg.settings.pause = opt.get_number("pause");

	Json profiles, matrix;
	try {
		load_files(cfg, profiles, matrix);
	} catch (const std::exception &e) {
		fprintf(stderr, "mtr run: %s\n", e.what());
		return 2;
	}
	if (opt.is_set("list")) {
		Json cases = select_cases(matrix, cfg.cases, cfg.modes);
		for (const auto &c : cases.items())
			printf("%-22s mode %-8s caller %s\n",
			       c.get("name").as_string().c_str(),
			       c.get("mode").as_string().c_str(),
			       c.get("caller").as_string("hw").c_str());
		return 0;
	}
	std::string bad = check_config(
		cfg, profiles, select_cases(matrix, cfg.cases, cfg.modes));
	if (!bad.empty())
		return opt.usage_error(bad);

	RunEvents ev;
	ev.log = [](const std::string &t) {
		if (t.compare(0, 7, "error: ") == 0)
			fprintf(stderr, "mtr run: %s\n", t.c_str() + 7);
		else
			printf("%s\n", t.c_str());
		fflush(stdout);
	};
	if (opt.is_set("verbose"))
		ev.transcript = [](const std::string &e) {
			printf("%s\n", e.c_str());
			fflush(stdout);
		};
	ev.summary = [](const std::string &text, const std::string &) {
		printf("%s", text.c_str());
	};
	return run_matrix(cfg, ev);
}

} // namespace mtr
