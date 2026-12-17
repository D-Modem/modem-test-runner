// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// agent.cpp - the modem agent (agent.h).
#include "agent.h"

#include "options.h"
#include "version.h"

#include <cstdio>
#include <stdexcept>

namespace mtr {

// Keep the settings.
Agent::Agent(std::string port_spec, std::string token)
	: port_spec_(std::move(port_spec)), token_(std::move(token))
{
}

// Close the port.
Agent::~Agent() = default;

// Open the port now.
void Agent::start()
{
	modem();
}

// Open the port of the modem.
std::unique_ptr<Port> Agent::open()
{
	return open_port(port_spec_);
}

// Set the function that gets each transcript line.
void Agent::set_log(Modem::LogFn log)
{
	log_ = log;
	if (modem_)
		modem_->set_log(log);
}

// The Modem.  Opens the port if it is not open.
Modem &Agent::modem()
{
	if (!modem_) {
		modem_.reset(new Modem(open(), name_, log_));
		modem_->note('#', "port " + port_spec_ + " open");
	}
	return *modem_;
}

// Close the port, if it is open.
void Agent::close_modem()
{
	modem_.reset();
}

namespace {

// The reply of a command, a dial or an answer.
Json at_reply(const AtResult &r, bool with_info)
{
	Json out = Json::object();
	out["final"] = r.final;
	out["lines"] = Json(r.lines);
	if (with_info) {
		std::vector<std::string> all = r.lines;
		all.push_back(r.final);
		out["info"] = parse_connect(all);
	}
	return out;
}

// The number argument key of req, or def.  Throws if a required
// argument (def < 0) is not there.
double num_arg(const Json &req, const char *key, double def = -1)
{
	const Json &v = req.get(key);
	if (v.is_number())
		return v.as_number();
	if (def < 0)
		throw std::invalid_argument(std::string("no argument ") + key);
	return def;
}

// The string argument key of req, or def.  Throws if a required
// argument (def null) is not there.
std::string str_arg(const Json &req, const char *key,
		    const char *def = nullptr)
{
	const Json &v = req.get(key);
	if (v.is_string())
		return v.as_string();
	if (!def)
		throw std::invalid_argument(std::string("no argument ") + key);
	return def;
}

} // namespace

// Obey one request and return the reply, without "ok".
Json Agent::handle(const Json &req)
{
	std::string op = req.get("op").as_string();
	if (op == "hello") {
		Json r = Json::object();
		r["agent"] = "d-modem-hwtest";
		r["version"] = protocol_version;
		r["port"] = port_spec_;
#ifdef _WIN32
		r["platform"] = "win32";
#else
		r["platform"] = "posix";
#endif
		r["program"] = std::string("modem-test-runner ") + MTR_VERSION;
		return r;
	}
	if (op == "close") {
		close_modem();
		return Json::object();
	}
	Modem &m = modem();
	if (op == "at")
		return at_reply(m.command(str_arg(req, "cmd"),
					  num_arg(req, "timeout", 5)),
				false);
	if (op == "dial")
		return at_reply(m.dial(str_arg(req, "cmd"),
				       num_arg(req, "timeout")),
				true);
	if (op == "answer")
		return at_reply(m.answer(num_arg(req, "timeout"),
					 str_arg(req, "cmd", "ATA")),
				true);
	if (op == "hangup") {
		Json r = Json::object();
		r["final"] = m.hangup(num_arg(req, "guard", 1.2));
		return r;
	}
	if (op == "send") {
		Json r = Json::object();
		r["seconds"] = m.send_pattern(
			(unsigned long)num_arg(req, "seed"),
			size_t(num_arg(req, "count")));
		return r;
	}
	if (op == "recv")
		return m.recv_pattern((unsigned long)num_arg(req, "seed"),
				      size_t(num_arg(req, "count")),
				      num_arg(req, "timeout"),
				      num_arg(req, "idle", 20));
	if (op == "flush") {
		m.flush();
		return Json::object();
	}
	if (op == "transcript") {
		Json r = Json::object();
		r["lines"] = Json(m.take_transcript());
		return r;
	}
	throw std::invalid_argument("unknown op '" + op + "'");
}

// Check the token, obey req, and return the reply with "ok".
Json Agent::reply_to(const Json &req, bool authorized)
{
	Json r;
	std::string op = req.get("op").as_string();
	if (op == "hello" && !token_.empty() &&
	    req.get("token").as_string() != token_) {
		r["ok"] = false;
		r["error"] = "wrong token";
		return r;
	}
	if (!authorized && op != "hello") {
		r["ok"] = false;
		r["error"] = "send hello with the token first";
		return r;
	}
	std::lock_guard<std::mutex> g(lock_);
	try {
		r = handle(req);
		r["ok"] = true;
	} catch (const std::invalid_argument &e) {
		r = Json::object();
		r["ok"] = false;
		r["error"] = e.what();
	} catch (const std::exception &e) {
		// (an error of the port: open it again at the next request,
		// for a USB modem that was disconnected)
		if (modem_ && op != "hello")
			close_modem();
		r = Json::object();
		r["ok"] = false;
		r["error"] = e.what();
	}
	return r;
}

// Read requests from one client and send the replies.
void Agent::serve_client(sock_t s, const std::string &peer,
			 const std::atomic<bool> *stop)
{
	if (log_)
		log_("# client " + peer);
	bool authorized = token_.empty();
	std::string buf, line;
	try {
		while (true) {
			// (with stop: wait in steps, so that a stop is seen)
			bool stopped = false;
			while (stop && buf.find('\n') == std::string::npos &&
			       !sock_wait(s, 0.25))
				if (*stop) {
					stopped = true;
					break;
				}
			if (stopped || !sock_read_line(s, buf, line))
				break;
			if (line.empty())
				continue;
			Json req, reply;
			try {
				req = Json::parse(line);
			} catch (const std::exception &e) {
				reply["ok"] = false;
				reply["error"] = std::string("bad JSON: ") + e.what();
			}
			if (reply.is_null()) {
				reply = reply_to(req, authorized);
				if (req.get("op").as_string() == "hello" &&
				    reply.get("ok").as_bool())
					authorized = true;
				reply["id"] = req.get("id");
			}
			std::string out = reply.dump() + "\n";
			sock_send_all(s, out.data(), out.size());
		}
	} catch (const std::exception &e) {
		if (log_)
			log_("# client " + peer + ": " + e.what());
	}
	sock_close(s);
	if (log_)
		log_("# client " + peer + " closed");
}

// Take the clients of the listen socket srv, one at a time.
void Agent::serve(sock_t srv, const std::atomic<bool> &stop)
{
	while (!stop) {
		if (!sock_wait(srv, 0.25))
			continue;
		std::string peer;
		sock_t c;
		try {
			c = tcp_accept(srv, peer);
		} catch (const std::exception &e) {
			if (log_)
				log_(std::string("# ") + e.what());
			break;
		}
		serve_client(c, peer, &stop);
	}
	std::lock_guard<std::mutex> g(lock_);
	close_modem();
}

// The "agent" command.
int agent_main(int argc, char **argv)
{
	Options opt("mtr agent",
		    "Operate the physical modem on this machine for "
		    "'mtr run' on the machine of dmodemd.");
	opt.add("port", "", "the serial port of the modem: COM3, "
			    "/dev/ttyUSB0, COM3,57600 or tcp://host:port; or "
			    "ari://host:port, where dmodem-ari sends its calls");
	opt.add("listen", "127.0.0.1:7356",
		"the TCP address for 'mtr run' (0.0.0.0:7356 accepts other "
		"machines)");
	opt.add("token", "", "a shared password; 'mtr run' must give the "
			     "same --token");
	opt.add("log", "", "append the transcript to this file");
	opt.flag("verbose", 'v', "print the transcript on the console");
	if (!opt.parse(argc, argv))
		return opt.exit_code();
	if (opt.get("port").empty())
		return opt.usage_error("give --port");

	std::string log_file = opt.get("log");
	bool verbose = opt.is_set("verbose");
	std::unique_ptr<Agent> made;
	try {
		// (the port opens at the first request; an ari:// end
		// listens now)
		made = make_agent(opt.get("port"), opt.get("token"));
	} catch (const std::exception &e) {
		fprintf(stderr, "mtr agent: %s\n", e.what());
		return 1;
	}
	Agent &agent = *made;
	agent.set_log([log_file, verbose](const std::string &entry) {
		if (verbose) {
			printf("%s\n", entry.c_str());
			fflush(stdout);
		}
		if (!log_file.empty()) {
			FILE *f = fopen(log_file.c_str(), "a");
			if (f) {
				fprintf(f, "%s\n", entry.c_str());
				fclose(f);
			}
		}
	});

	std::string host;
	int port = 0;
	sock_t srv;
	try {
		split_host_port(opt.get("listen"), "127.0.0.1", host, port);
		srv = tcp_listen(host, port);
	} catch (const std::exception &e) {
		fprintf(stderr, "mtr agent: %s\n", e.what());
		return 1;
	}
	printf("mtr agent %s: port %s, listen %s:%d\n", MTR_VERSION,
	       opt.get("port").c_str(), host.c_str(), tcp_local_port(srv));
	if (opt.get("token").empty() && host.compare(0, 4, "127.") != 0)
		printf("mtr agent: warning: no --token, so each machine that "
		       "can connect can operate the modem\n");
	fflush(stdout);
	std::atomic<bool> never{false};
	agent.serve(srv, never);
	sock_close(srv);
	return 1;
}

} // namespace mtr
