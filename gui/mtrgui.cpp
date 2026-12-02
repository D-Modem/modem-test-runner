// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// mtrgui.cpp - mtr-gui: the Windows GUI of mtr, made with clang-retro's
// MFC.  It is a property sheet with two pages:
//
//   Agent   operates the physical modem on this machine (as "mtr agent").
//   Run     runs the test matrix (as "mtr run").
//
// Each page does its work in a worker thread.  The worker thread sends
// its text to the page with PostMessage, and the page shows the text in
// the thread of the GUI.  docs/gui.md tells how to use the program.
#include <afxwin.h>
#include <afxcmn.h>
#include <afxdlgs.h>

#include "resource.h"

#include "agent.h"
#include "net.h"
#include "runner.h"
#include "version.h"

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using mtr::Json;

namespace {

// The messages that a worker thread posts to a page.
enum {
	// lParam: a std::string * with a line of text.  The page deletes it.
	WM_MTR_LOG = WM_APP + 1,
	// lParam: a std::string * with a case result (JSON).
	WM_MTR_RESULT,
	// lParam: a std::string * with the status line.
	WM_MTR_STATUS,
	// wParam: the exit code of the worker.  The worker has stopped.
	WM_MTR_DONE,
};

// The maximum number of characters in a log box.  (An edit control of
// Windows 95 and 98 holds approximately 32 KB.)
const int max_log = 28000;

// Post text to the window hwnd as the message msg.  The window deletes
// the text.  If the window does not get the message, delete the text.
void post_text(HWND hwnd, UINT msg, const std::string &text)
{
	std::string *p = new std::string(text);
	if (!::PostMessage(hwnd, msg, 0, (LPARAM)p))
		delete p;
}

// Take the text of a message from post_text().
std::string take_text(LPARAM lParam)
{
	std::unique_ptr<std::string> p((std::string *)lParam);
	return p ? *p : std::string();
}

// Add a line to the end of the log box edit.  Remove the oldest lines
// if the box has too much text.
void append_log(CEdit &edit, const std::string &line)
{
	std::string text;
	for (char ch : line) {
		if (ch == '\n')
			text += "\r\n";
		else if (ch != '\r')
			text += ch;
	}
	text += "\r\n";
	int len = edit.GetWindowTextLength();
	if (len + int(text.size()) > max_log) {
		// (remove the first half, to the start of a line)
		int cut = edit.LineIndex(edit.LineFromChar(len / 2) + 1);
		if (cut <= 0)
			cut = len / 2;
		edit.SetSel(0, cut);
		edit.ReplaceSel("");
		len = edit.GetWindowTextLength();
	}
	edit.SetSel(len, len);
	edit.ReplaceSel(text.c_str());
}

// The text of the control id of the window w.
std::string item_text(CWnd *w, int id)
{
	CString s;
	w->GetDlgItemText(id, s);
	return std::string((LPCTSTR)s);
}

// A setting from the registry (HKCU\Software\D-Modem\mtr-gui).
std::string load_setting(const char *section, const char *key,
			 const char *def)
{
	CString s = AfxGetApp()->GetProfileString(section, key, def);
	return std::string((LPCTSTR)s);
}

// Write a setting to the registry.
void save_setting(const char *section, const char *key,
		  const std::string &value)
{
	AfxGetApp()->WriteProfileString(section, key, value.c_str());
}

// The long value of text, or def if text is not a number.
long to_long(const std::string &text, long def)
{
	char *end = nullptr;
	long v = strtol(text.c_str(), &end, 10);
	if (text.empty() || (end && *end))
		return def;
	return v;
}

} // namespace

// ---------------------------------------------------------------------
// The Agent page: "mtr agent" in a window.

class CAgentPage : public CPropertyPage {
public:
	// Make the page from the dialog IDD_AGENT.
	CAgentPage() : CPropertyPage(IDD_AGENT) {}

	// True while the agent runs.
	bool busy() const { return worker_.joinable(); }

protected:
	// Fill the controls and read the settings.
	BOOL OnInitDialog() override;
	// Start the agent.
	afx_msg void OnStart();
	// Tell the agent to stop.
	afx_msg void OnStop();
	// Change "Show the AT transcript".
	afx_msg void OnVerbose();
	// Stop the agent before the page closes.
	afx_msg void OnDestroy();
	// Show a line from the worker thread.
	afx_msg LRESULT OnLog(WPARAM, LPARAM);
	// The worker thread stopped.
	afx_msg LRESULT OnDone(WPARAM, LPARAM);
	DECLARE_MESSAGE_MAP()

private:
	// Enable the controls for "running" or "stopped".
	void show_running(bool running);
	// Wait for the worker thread, and release the agent and the socket.
	void finish();

	CEdit log_;
	std::unique_ptr<mtr::Agent> agent_;
	mtr::sock_t srv_ = mtr::bad_sock;
	std::thread worker_;
	std::atomic<bool> stop_{false};
	std::atomic<bool> verbose_{false};
};

BEGIN_MESSAGE_MAP(CAgentPage, CPropertyPage)
	ON_BN_CLICKED(IDC_AG_START, OnStart)
	ON_BN_CLICKED(IDC_AG_STOP, OnStop)
	ON_BN_CLICKED(IDC_AG_VERBOSE, OnVerbose)
	ON_WM_DESTROY()
	ON_MESSAGE(WM_MTR_LOG, OnLog)
	ON_MESSAGE(WM_MTR_DONE, OnDone)
END_MESSAGE_MAP()

// Fill the controls and read the settings.
BOOL CAgentPage::OnInitDialog()
{
	CPropertyPage::OnInitDialog();
	log_.SubclassDlgItem(IDC_AG_LOG, this);
	CComboBox *port = (CComboBox *)GetDlgItem(IDC_AG_PORT);
	for (int i = 1; i <= 8; i++) {
		char name[8];
		snprintf(name, sizeof name, "COM%d", i);
		port->AddString(name);
	}
	CComboBox *baud = (CComboBox *)GetDlgItem(IDC_AG_BAUD);
	for (const char *b : {"9600", "19200", "38400", "57600", "115200"})
		baud->AddString(b);
	SetDlgItemText(IDC_AG_PORT, load_setting("Agent", "Port", "COM3").c_str());
	SetDlgItemText(IDC_AG_BAUD, load_setting("Agent", "Speed", "115200").c_str());
	SetDlgItemText(IDC_AG_LISTEN,
		       load_setting("Agent", "Listen", "0.0.0.0:7356").c_str());
	SetDlgItemText(IDC_AG_TOKEN, load_setting("Agent", "Token", "").c_str());
	verbose_ = load_setting("Agent", "Verbose", "1") == "1";
	CheckDlgButton(IDC_AG_VERBOSE, verbose_ ? BST_CHECKED : BST_UNCHECKED);
	show_running(false);
	return TRUE;
}

// Enable the controls for "running" or "stopped".
void CAgentPage::show_running(bool running)
{
	for (int id : {IDC_AG_PORT, IDC_AG_BAUD, IDC_AG_LISTEN, IDC_AG_TOKEN,
		       IDC_AG_START})
		GetDlgItem(id)->EnableWindow(!running);
	GetDlgItem(IDC_AG_STOP)->EnableWindow(running);
}

// Start the agent: open the listen socket here, then serve the clients
// in a worker thread.
void CAgentPage::OnStart()
{
	if (busy())
		return;
	std::string port = item_text(this, IDC_AG_PORT);
	std::string baud = item_text(this, IDC_AG_BAUD);
	std::string listen = item_text(this, IDC_AG_LISTEN);
	std::string token = item_text(this, IDC_AG_TOKEN);
	if (port.empty()) {
		AfxMessageBox("Type the port of the modem (for example COM3).");
		return;
	}
	save_setting("Agent", "Port", port);
	save_setting("Agent", "Speed", baud);
	save_setting("Agent", "Listen", listen);
	save_setting("Agent", "Token", token);
	// (a speed goes after the port name: COM3,57600; tcp:// has none)
	std::string spec = port;
	if (!baud.empty() && port.compare(0, 6, "tcp://") != 0)
		spec += "," + baud;

	std::string host;
	int tcp_port = 0;
	try {
		mtr::split_host_port(listen, "0.0.0.0", host, tcp_port);
		srv_ = mtr::tcp_listen(host, tcp_port);
	} catch (const std::exception &e) {
		append_log(log_, std::string("error: ") + e.what());
		SetDlgItemText(IDC_AG_STATUS, "Stopped.");
		return;
	}
	char status[160];
	snprintf(status, sizeof status, "Running: port %s, listen %s:%d.",
		 spec.c_str(), host.c_str(), mtr::tcp_local_port(srv_));
	SetDlgItemText(IDC_AG_STATUS, status);
	append_log(log_, std::string("mtr agent ") + MTR_VERSION + ": " +
				 (status + 9));
	if (token.empty() && host.compare(0, 4, "127.") != 0)
		append_log(log_, "warning: no token, so each machine that can "
				 "connect can operate the modem");

	agent_.reset(new mtr::Agent(spec, token));
	HWND hwnd = m_hWnd;
	std::atomic<bool> *verbose = &verbose_;
	agent_->set_log([hwnd, verbose](const std::string &line) {
		// (client lines start with "#"; transcript lines with a time)
		if (*verbose || (!line.empty() && line[0] == '#'))
			post_text(hwnd, WM_MTR_LOG, line);
	});
	stop_ = false;
	mtr::Agent *agent = agent_.get();
	mtr::sock_t srv = srv_;
	std::atomic<bool> *stop = &stop_;
	worker_ = std::thread([hwnd, agent, srv, stop]() {
		agent->serve(srv, *stop);
		::PostMessage(hwnd, WM_MTR_DONE, 0, 0);
	});
	show_running(true);
}

// Tell the agent to stop.  It stops after the current request.
void CAgentPage::OnStop()
{
	if (!busy())
		return;
	stop_ = true;
	GetDlgItem(IDC_AG_STOP)->EnableWindow(FALSE);
	SetDlgItemText(IDC_AG_STATUS, "Stopping...");
}

// Change "Show the AT transcript".
void CAgentPage::OnVerbose()
{
	verbose_ = IsDlgButtonChecked(IDC_AG_VERBOSE) == BST_CHECKED;
	save_setting("Agent", "Verbose", verbose_ ? "1" : "0");
}

// Wait for the worker thread, and release the agent and the socket.
void CAgentPage::finish()
{
	if (worker_.joinable())
		worker_.join();
	if (agent_) {
		mtr::sock_close(srv_);
		agent_.reset();
	}
}

// Show a line from the worker thread.
LRESULT CAgentPage::OnLog(WPARAM, LPARAM lParam)
{
	append_log(log_, take_text(lParam));
	return 0;
}

// The worker thread stopped.
LRESULT CAgentPage::OnDone(WPARAM, LPARAM)
{
	finish();
	SetDlgItemText(IDC_AG_STATUS, "Stopped.");
	append_log(log_, "Stopped.");
	show_running(false);
	return 0;
}

// Stop the agent before the page closes.
void CAgentPage::OnDestroy()
{
	stop_ = true;
	finish();
	CPropertyPage::OnDestroy();
}

// ---------------------------------------------------------------------
// The Run page: "mtr run" in a window.

class CRunPage : public CPropertyPage {
public:
	// Make the page from the dialog IDD_RUN.
	CRunPage() : CPropertyPage(IDD_RUN) {}

	// True while a run is in progress.
	bool busy() const { return worker_.joinable(); }

protected:
	// Fill the controls and read the settings.
	BOOL OnInitDialog() override;
	// Start the selected cases.
	afx_msg void OnStart();
	// Send the probe commands only.
	afx_msg void OnProbe();
	// Stop the run before the next case.
	afx_msg void OnStop();
	// Select all the cases.
	afx_msg void OnAll();
	// Select no case.
	afx_msg void OnNone();
	// Enable the controls of the selected modem end.
	afx_msg void OnUseEnd();
	// Stop the run before the page closes.
	afx_msg void OnDestroy();
	// Show a line from the worker thread.
	afx_msg LRESULT OnLog(WPARAM, LPARAM);
	// Show a case result from the worker thread.
	afx_msg LRESULT OnResult(WPARAM, LPARAM);
	// Show the status line from the worker thread.
	afx_msg LRESULT OnStatus(WPARAM, LPARAM);
	// The worker thread stopped.
	afx_msg LRESULT OnDone(WPARAM, LPARAM);
	DECLARE_MESSAGE_MAP()

private:
	// Read the settings of the run from the controls.  Return false
	// (after a message) if a setting is not correct.
	bool read_config(mtr::RunConfig &cfg);
	// Start a run (or a probe) in a worker thread.
	void start(bool probe);
	// Enable the controls for "running" or "stopped".
	void show_running(bool running);
	// Check or clear all the cases.
	void check_all(bool on);

	CEdit log_;
	CListCtrl cases_, results_;
	std::thread worker_;
	std::atomic<bool> stop_{false};
	bool probe_ = false;
};

BEGIN_MESSAGE_MAP(CRunPage, CPropertyPage)
	ON_BN_CLICKED(IDC_RN_START, OnStart)
	ON_BN_CLICKED(IDC_RN_PROBE, OnProbe)
	ON_BN_CLICKED(IDC_RN_STOP, OnStop)
	ON_BN_CLICKED(IDC_RN_ALL, OnAll)
	ON_BN_CLICKED(IDC_RN_NONE, OnNone)
	ON_BN_CLICKED(IDC_RN_USE_AGENT, OnUseEnd)
	ON_BN_CLICKED(IDC_RN_USE_PORT, OnUseEnd)
	ON_WM_DESTROY()
	ON_MESSAGE(WM_MTR_LOG, OnLog)
	ON_MESSAGE(WM_MTR_RESULT, OnResult)
	ON_MESSAGE(WM_MTR_STATUS, OnStatus)
	ON_MESSAGE(WM_MTR_DONE, OnDone)
END_MESSAGE_MAP()

// Fill the controls from the built-in profiles and matrix, and read
// the settings.
BOOL CRunPage::OnInitDialog()
{
	CPropertyPage::OnInitDialog();
	log_.SubclassDlgItem(IDC_RN_LOG, this);
	cases_.SubclassDlgItem(IDC_RN_CASES, this);
	results_.SubclassDlgItem(IDC_RN_RESULTS, this);
	cases_.SetExtendedStyle(LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
	results_.SetExtendedStyle(LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
	cases_.InsertColumn(0, "Case", LVCFMT_LEFT, 105);
	cases_.InsertColumn(1, "Mode", LVCFMT_LEFT, 50);
	cases_.InsertColumn(2, "Caller", LVCFMT_LEFT, 50);
	const char *cols[] = {"Case", "Run", "Result", "Modulation",
			      "D-Modem", "Modem", "Notes"};
	const int widths[] = {110, 35, 50, 80, 110, 110, 200};
	for (int i = 0; i < 7; i++)
		results_.InsertColumn(i, cols[i], LVCFMT_LEFT, widths[i]);

	mtr::RunConfig def;
	Json profiles, matrix;
	try {
		mtr::load_files(def, profiles, matrix);
	} catch (const std::exception &e) {
		append_log(log_, std::string("error: ") + e.what());
	}
	CComboBox *profile = (CComboBox *)GetDlgItem(IDC_RN_PROFILE);
	for (const auto &p : profiles.members())
		if (p.second.is_object())
			profile->AddString(p.first.c_str());
	std::string want = load_setting("Run", "Profile", def.hw_profile.c_str());
	if (profile->SelectString(-1, want.c_str()) == CB_ERR)
		profile->SetCurSel(0);

	std::string unchecked = "," + load_setting("Run", "Unchecked", "") + ",";
	const Json &list = matrix.get("cases");
	for (size_t i = 0; i < list.size(); i++) {
		const Json &c = list[i];
		std::string name = c.get("name").as_string();
		int n = cases_.InsertItem(int(i), name.c_str());
		cases_.SetItemText(n, 1, c.get("mode").as_string().c_str());
		cases_.SetItemText(n, 2, c.get("caller").as_string().c_str());
		cases_.SetCheck(n, unchecked.find("," + name + ",") ==
					   std::string::npos);
	}

	SetDlgItemText(IDC_RN_DMODEM,
		       load_setting("Run", "DModem", "").c_str());
	SetDlgItemText(IDC_RN_AGENT,
		       load_setting("Run", "Agent", "").c_str());
	SetDlgItemText(IDC_RN_TOKEN, load_setting("Run", "Token", "").c_str());
	SetDlgItemText(IDC_RN_HWPORT, load_setting("Run", "HwPort", "COM3").c_str());
	SetDlgItemText(IDC_RN_DIAL_DM, load_setting("Run", "DialDModem", "").c_str());
	SetDlgItemText(IDC_RN_DIAL_HW, load_setting("Run", "DialHw", "").c_str());
	SetDlgItemText(IDC_RN_BYTES, load_setting("Run", "Bytes", "20000").c_str());
	SetDlgItemText(IDC_RN_REPEAT, load_setting("Run", "Repeat", "1").c_str());
	SetDlgItemText(IDC_RN_OUT, load_setting("Run", "Out", "").c_str());
	bool use_agent = load_setting("Run", "UseAgent", "1") == "1";
	CheckRadioButton(IDC_RN_USE_AGENT, IDC_RN_USE_PORT,
			 use_agent ? IDC_RN_USE_AGENT : IDC_RN_USE_PORT);
	show_running(false);
	return TRUE;
}

// Enable the controls of the selected modem end (agent or local port).
void CRunPage::OnUseEnd()
{
	if (busy())
		return;
	bool agent = IsDlgButtonChecked(IDC_RN_USE_AGENT) == BST_CHECKED;
	GetDlgItem(IDC_RN_AGENT)->EnableWindow(agent);
	GetDlgItem(IDC_RN_TOKEN)->EnableWindow(agent);
	GetDlgItem(IDC_RN_HWPORT)->EnableWindow(!agent);
}

// Enable the controls for "running" or "stopped".
void CRunPage::show_running(bool running)
{
	for (int id : {IDC_RN_DMODEM, IDC_RN_USE_AGENT, IDC_RN_USE_PORT,
		       IDC_RN_AGENT, IDC_RN_TOKEN, IDC_RN_HWPORT,
		       IDC_RN_PROFILE, IDC_RN_DIAL_DM, IDC_RN_DIAL_HW,
		       IDC_RN_BYTES, IDC_RN_REPEAT, IDC_RN_OUT, IDC_RN_CASES,
		       IDC_RN_ALL, IDC_RN_NONE, IDC_RN_PROBE, IDC_RN_START})
		GetDlgItem(id)->EnableWindow(!running);
	GetDlgItem(IDC_RN_STOP)->EnableWindow(running);
	if (!running)
		OnUseEnd();
}

// Check or clear all the cases.
void CRunPage::check_all(bool on)
{
	for (int i = 0; i < cases_.GetItemCount(); i++)
		cases_.SetCheck(i, on);
}

// Select all the cases.
void CRunPage::OnAll()
{
	check_all(true);
}

// Select no case.
void CRunPage::OnNone()
{
	check_all(false);
}

// Read the settings of the run from the controls, and save them.
// Return false (after a message) if a setting is not correct.
bool CRunPage::read_config(mtr::RunConfig &cfg)
{
	bool use_agent = IsDlgButtonChecked(IDC_RN_USE_AGENT) == BST_CHECKED;
	cfg.dmodem = item_text(this, IDC_RN_DMODEM);
	cfg.token = item_text(this, IDC_RN_TOKEN);
	if (use_agent)
		cfg.agent = item_text(this, IDC_RN_AGENT);
	else
		cfg.hw_port = item_text(this, IDC_RN_HWPORT);
	cfg.hw_profile = item_text(this, IDC_RN_PROFILE);
	cfg.settings.dial_dmodem = item_text(this, IDC_RN_DIAL_DM);
	cfg.settings.dial_hw = item_text(this, IDC_RN_DIAL_HW);
	cfg.settings.bytes = to_long(item_text(this, IDC_RN_BYTES), -1);
	cfg.repeat = to_long(item_text(this, IDC_RN_REPEAT), -1);
	cfg.out = item_text(this, IDC_RN_OUT);

	std::string unchecked;
	for (int i = 0; i < cases_.GetItemCount(); i++) {
		std::string name = (LPCTSTR)cases_.GetItemText(i, 0);
		if (cases_.GetCheck(i))
			cfg.cases.push_back(name);
		else
			unchecked += (unchecked.empty() ? "" : ",") + name;
	}

	save_setting("Run", "DModem", cfg.dmodem);
	save_setting("Run", "UseAgent", use_agent ? "1" : "0");
	save_setting("Run", "Agent", item_text(this, IDC_RN_AGENT));
	save_setting("Run", "Token", cfg.token);
	save_setting("Run", "HwPort", item_text(this, IDC_RN_HWPORT));
	save_setting("Run", "Profile", cfg.hw_profile);
	save_setting("Run", "DialDModem", cfg.settings.dial_dmodem);
	save_setting("Run", "DialHw", cfg.settings.dial_hw);
	save_setting("Run", "Bytes", item_text(this, IDC_RN_BYTES));
	save_setting("Run", "Repeat", item_text(this, IDC_RN_REPEAT));
	save_setting("Run", "Out", cfg.out);
	save_setting("Run", "Unchecked", unchecked);

	if (cfg.dmodem.empty()) {
		AfxMessageBox("Type the port of D-Modem.");
		return false;
	}
	if (use_agent ? cfg.agent.empty() : cfg.hw_port.empty()) {
		AfxMessageBox(use_agent ? "Type the address of the agent "
					  "(host:port)."
					: "Type the port of the modem.");
		return false;
	}
	if (cfg.settings.bytes <= 0 || cfg.repeat <= 0) {
		AfxMessageBox("Bytes and Repeat must be numbers more than 0.");
		return false;
	}
	if (cfg.cases.empty()) {
		AfxMessageBox("Select one or more cases.");
		return false;
	}
	return true;
}

// Start a run (or a probe) in a worker thread.
void CRunPage::start(bool probe)
{
	if (busy())
		return;
	mtr::RunConfig cfg;
	if (!read_config(cfg))
		return;
	cfg.probe = probe;
	probe_ = probe;
	if (!probe)
		results_.DeleteAllItems();
	stop_ = false;

	HWND hwnd = m_hWnd;
	std::atomic<bool> *stop = &stop_;
	worker_ = std::thread([hwnd, stop, cfg]() {
		mtr::RunEvents ev;
		ev.log = [hwnd](const std::string &line) {
			post_text(hwnd, WM_MTR_LOG, line);
		};
		ev.case_start = [hwnd](const Json &c, int run) {
			char buf[160];
			snprintf(buf, sizeof buf, "Running %s, run %d...",
				 c.get("name").as_string().c_str(), run);
			post_text(hwnd, WM_MTR_STATUS, buf);
		};
		ev.case_done = [hwnd](const Json &r) {
			post_text(hwnd, WM_MTR_RESULT, r.dump());
		};
		ev.summary = [hwnd](const std::string &text,
				    const std::string &out) {
			// (the last line of the summary: "N of M runs passed.")
			std::string last = text;
			while (!last.empty() && last.back() == '\n')
				last.pop_back();
			size_t nl = last.rfind('\n');
			if (nl != std::string::npos)
				last = last.substr(nl + 1);
			post_text(hwnd, WM_MTR_LOG,
				  last + " The files are in " + out + ".");
		};
		ev.stop = [stop]() { return stop->load(); };
		int code = 2;
		try {
			code = mtr::run_matrix(cfg, ev);
		} catch (const std::exception &e) {
			post_text(hwnd, WM_MTR_LOG,
				  std::string("error: ") + e.what());
		}
		::PostMessage(hwnd, WM_MTR_DONE, (WPARAM)code, 0);
	});
	SetDlgItemText(IDC_RN_STATUS, probe ? "Probing..." : "Starting...");
	show_running(true);
}

// Start the selected cases.
void CRunPage::OnStart()
{
	start(false);
}

// Send the probe commands only.
void CRunPage::OnProbe()
{
	start(true);
}

// Stop the run before the next case.
void CRunPage::OnStop()
{
	if (!busy())
		return;
	stop_ = true;
	GetDlgItem(IDC_RN_STOP)->EnableWindow(FALSE);
	SetDlgItemText(IDC_RN_STATUS, "Stopping after this case...");
}

// Show a line from the worker thread.
LRESULT CRunPage::OnLog(WPARAM, LPARAM lParam)
{
	append_log(log_, take_text(lParam));
	return 0;
}

// Show the status line from the worker thread.
LRESULT CRunPage::OnStatus(WPARAM, LPARAM lParam)
{
	std::string text = take_text(lParam);
	if (!stop_)
		SetDlgItemText(IDC_RN_STATUS, text.c_str());
	return 0;
}

// Show a case result from the worker thread in the results list.
LRESULT CRunPage::OnResult(WPARAM, LPARAM lParam)
{
	Json r;
	try {
		r = Json::parse(take_text(lParam));
	} catch (const std::exception &) {
		return 0;
	}
	// (the CONNECT line of an end, or its final result)
	auto side = [&](const char *n) {
		const Json &s = r.get(n);
		return s.get("info").get("connect").as_string(
			s.get("final").as_string());
	};
	std::string mods;
	for (const char *n : {"dmodem", "hw"}) {
		std::string m = r.get(n).get("info").get("modulation").as_string();
		if (!m.empty())
			mods += (mods.empty() ? "" : "/") + m;
	}
	char run[16];
	snprintf(run, sizeof run, "%lld", r.get("run").as_int());
	int n = results_.InsertItem(results_.GetItemCount(),
				    r.get("case").as_string().c_str());
	results_.SetItemText(n, 1, run);
	results_.SetItemText(n, 2, r.get("verdict").as_string().c_str());
	results_.SetItemText(n, 3, mods.c_str());
	results_.SetItemText(n, 4, side("dmodem").c_str());
	results_.SetItemText(n, 5, side("hw").c_str());
	results_.SetItemText(n, 6, r.get("reason").as_string().c_str());
	results_.EnsureVisible(n, FALSE);
	return 0;
}

// The worker thread stopped: show the exit code.
LRESULT CRunPage::OnDone(WPARAM wParam, LPARAM)
{
	if (worker_.joinable())
		worker_.join();
	int code = int(wParam);
	bool ran = results_.GetItemCount() > 0;
	const char *text;
	if (probe_)
		text = code == 0 ? "Done: probe.json is in the output folder."
				 : "The probe failed. Read the log.";
	else if (code == 0)
		text = "Done: all the runs passed.";
	else if (!ran)
		text = stop_ ? "Stopped." : "The run could not start. Read the log.";
	else
		text = stop_ ? "Stopped: one or more runs failed."
			     : "Done: one or more runs failed.";
	SetDlgItemText(IDC_RN_STATUS, text);
	show_running(false);
	return 0;
}

// Stop the run before the page closes.
void CRunPage::OnDestroy()
{
	stop_ = true;
	if (worker_.joinable())
		worker_.join();
	CPropertyPage::OnDestroy();
}

// ---------------------------------------------------------------------
// The main window and the application.

class CMainSheet : public CPropertySheet {
public:
	// Make the sheet with its two pages.
	CMainSheet();

protected:
	// Hide OK and Apply, and change Cancel to Close.
	BOOL OnInitDialog() override;
	// Ignore Enter (IDOK).  Do not close while a page is busy.
	BOOL OnCommand(WPARAM wParam, LPARAM lParam) override;

private:
	CAgentPage agent_;
	CRunPage run_;
};

// Make the sheet with its two pages.
CMainSheet::CMainSheet()
	: CPropertySheet("D-Modem hardware test (mtr " MTR_VERSION ")")
{
	m_psh.dwFlags |= PSH_NOAPPLYNOW;
	AddPage(&run_);
	AddPage(&agent_);
	std::string page = load_setting("Window", "Page", "0");
	if (page == "1")
		m_psh.nStartPage = 1;
}

// Hide OK and Apply, and change Cancel to Close.
BOOL CMainSheet::OnInitDialog()
{
	BOOL r = CPropertySheet::OnInitDialog();
	for (int id : {IDOK, ID_APPLY_NOW, IDHELP})
		if (CWnd *w = GetDlgItem(id))
			w->ShowWindow(SW_HIDE);
	if (CWnd *w = GetDlgItem(IDCANCEL))
		w->SetWindowText("Close");
	// (a minimize box, and the icon of the program)
	ModifyStyle(0, WS_MINIMIZEBOX | WS_SYSMENU);
	HICON icon = AfxGetApp()->LoadIcon(IDR_MAINFRAME);
	if (icon) {
		SetIcon(icon, TRUE);
		SetIcon(icon, FALSE);
	}
	return r;
}

// Ignore Enter (IDOK).  Do not close while a page is busy.
BOOL CMainSheet::OnCommand(WPARAM wParam, LPARAM lParam)
{
	if (LOWORD(wParam) == IDOK)
		return TRUE;
	if (LOWORD(wParam) == IDCANCEL) {
		if (run_.busy() || agent_.busy()) {
			MessageBox("Stop the run and the agent first.",
				   "mtr", MB_OK | MB_ICONINFORMATION);
			return TRUE;
		}
		save_setting("Window", "Page",
			     GetActiveIndex() == 1 ? "1" : "0");
	}
	return CPropertySheet::OnCommand(wParam, lParam);
}

class CMtrApp : public CWinApp {
public:
	// Show the main window until it closes.
	BOOL InitInstance() override;
};

// Show the main window until it closes.
BOOL CMtrApp::InitInstance()
{
	InitCommonControls();
	try {
		mtr::net_init();
	} catch (const std::exception &e) {
		AfxMessageBox(e.what());
		return FALSE;
	}
	SetRegistryKey("D-Modem");
	CMainSheet sheet;
	m_pMainWnd = &sheet;
	sheet.DoModal();
	m_pMainWnd = nullptr;
	return FALSE;
}

CMtrApp theApp;
