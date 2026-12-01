// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// json.cpp - the JSON value, parser and writer (json.h).
#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace mtr {

namespace {

const Json null_value;
const std::string empty_string;

// The parser: a position in the text, and the functions for each part.
struct Parser {
	const std::string &s;
	size_t i = 0;

	// Throw an error that gives the offset.
	[[noreturn]] void fail(const char *what)
	{
		char buf[96];
		snprintf(buf, sizeof buf, "JSON: %s at offset %lu", what,
			 (unsigned long)i);
		throw std::runtime_error(buf);
	}

	// Skip spaces, tabs, CRs and LFs.
	void ws()
	{
		while (i < s.size() && (s[i] == ' ' || s[i] == '\t' ||
					s[i] == '\r' || s[i] == '\n'))
			i++;
	}

	// Read the literal word w (true, false, null).
	void word(const char *w)
	{
		for (const char *p = w; *p; p++, i++)
			if (i >= s.size() || s[i] != *p)
				fail("bad literal");
	}

	// Read four hex digits.
	unsigned hex4()
	{
		if (i + 4 > s.size())
			fail("short \\u escape");
		unsigned v = 0;
		for (int k = 0; k < 4; k++) {
			char c = s[i++];
			v <<= 4;
			if (c >= '0' && c <= '9')
				v |= unsigned(c - '0');
			else if (c >= 'a' && c <= 'f')
				v |= unsigned(c - 'a' + 10);
			else if (c >= 'A' && c <= 'F')
				v |= unsigned(c - 'A' + 10);
			else
				fail("bad \\u escape");
		}
		return v;
	}

	// Read a string, after its opening quote.
	std::string string()
	{
		std::string out;
		while (true) {
			if (i >= s.size())
				fail("open string");
			char c = s[i++];
			if (c == '"')
				return out;
			if (c != '\\') {
				out += c;
				continue;
			}
			if (i >= s.size())
				fail("open escape");
			char e = s[i++];
			switch (e) {
			case '"': out += '"'; break;
			case '\\': out += '\\'; break;
			case '/': out += '/'; break;
			case 'b': out += '\b'; break;
			case 'f': out += '\f'; break;
			case 'n': out += '\n'; break;
			case 'r': out += '\r'; break;
			case 't': out += '\t'; break;
			case 'u': {
				unsigned cp = hex4();
				if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= s.size() &&
				    s[i] == '\\' && s[i + 1] == 'u') {
					i += 2;
					unsigned lo = hex4();
					cp = 0x10000 + ((cp - 0xD800) << 10) +
					     (lo - 0xDC00);
				}
				if (cp < 0x100) {
					// (a byte: the writer's form of Latin-1)
					out += char(cp);
				} else if (cp < 0x800) {
					out += char(0xC0 | (cp >> 6));
					out += char(0x80 | (cp & 0x3F));
				} else if (cp < 0x10000) {
					out += char(0xE0 | (cp >> 12));
					out += char(0x80 | ((cp >> 6) & 0x3F));
					out += char(0x80 | (cp & 0x3F));
				} else {
					out += char(0xF0 | (cp >> 18));
					out += char(0x80 | ((cp >> 12) & 0x3F));
					out += char(0x80 | ((cp >> 6) & 0x3F));
					out += char(0x80 | (cp & 0x3F));
				}
				break;
			}
			default:
				fail("bad escape");
			}
		}
	}

	// Read a number.
	double number()
	{
		size_t start = i;
		if (i < s.size() && (s[i] == '-' || s[i] == '+'))
			i++;
		while (i < s.size() &&
		       ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' ||
			s[i] == 'e' || s[i] == 'E' || s[i] == '-' || s[i] == '+'))
			i++;
		std::string t = s.substr(start, i - start);
		char *end = nullptr;
		double v = strtod(t.c_str(), &end);
		if (t.empty() || *end)
			fail("bad number");
		return v;
	}

	// Read one value.
	Json value(int depth)
	{
		if (depth > 64)
			fail("too deep");
		ws();
		if (i >= s.size())
			fail("no value");
		char c = s[i];
		if (c == '{') {
			i++;
			Json o = Json::object();
			ws();
			if (i < s.size() && s[i] == '}') {
				i++;
				return o;
			}
			while (true) {
				ws();
				if (i >= s.size() || s[i] != '"')
					fail("no key");
				i++;
				std::string k = string();
				ws();
				if (i >= s.size() || s[i] != ':')
					fail("no colon");
				i++;
				o[k] = value(depth + 1);
				ws();
				if (i < s.size() && s[i] == ',') {
					i++;
					continue;
				}
				if (i < s.size() && s[i] == '}') {
					i++;
					return o;
				}
				fail("bad object");
			}
		}
		if (c == '[') {
			i++;
			Json a = Json::array();
			ws();
			if (i < s.size() && s[i] == ']') {
				i++;
				return a;
			}
			while (true) {
				a.push(value(depth + 1));
				ws();
				if (i < s.size() && s[i] == ',') {
					i++;
					continue;
				}
				if (i < s.size() && s[i] == ']') {
					i++;
					return a;
				}
				fail("bad array");
			}
		}
		if (c == '"') {
			i++;
			return Json(string());
		}
		if (c == 't') {
			word("true");
			return Json(true);
		}
		if (c == 'f') {
			word("false");
			return Json(false);
		}
		if (c == 'n') {
			word("null");
			return Json();
		}
		return Json(number());
	}
};

} // namespace

// An array of strings.
Json::Json(const std::vector<std::string> &v) : type_(Array)
{
	for (const auto &s : v)
		arr_.emplace_back(s);
}

// An empty array.
Json Json::array()
{
	Json j;
	j.type_ = Array;
	return j;
}

// An empty object.
Json Json::object()
{
	Json j;
	j.type_ = Object;
	return j;
}

// The boolean value: false for null, 0 and "".
bool Json::as_bool() const
{
	switch (type_) {
	case Null: return false;
	case Bool:
	case Number: return num_ != 0;
	case String: return !str_.empty();
	default: return true;
	}
}

// The number value, or def if the value is not a number.
double Json::as_number(double def) const
{
	return type_ == Number || type_ == Bool ? num_ : def;
}

// The number value as an integer, or def.
long long Json::as_int(long long def) const
{
	return type_ == Number || type_ == Bool ? (long long)std::llround(num_)
						 : def;
}

// The string value, or "" if the value is not a string.
const std::string &Json::as_string() const
{
	return type_ == String ? str_ : empty_string;
}

// The string value, or def if the value is not a string.
std::string Json::as_string(const std::string &def) const
{
	return type_ == String ? str_ : def;
}

// The number of items of an array or an object.
size_t Json::size() const
{
	if (type_ == Array)
		return arr_.size();
	if (type_ == Object)
		return obj_.size();
	return 0;
}

// Item i of an array.
const Json &Json::operator[](size_t i) const
{
	return type_ == Array && i < arr_.size() ? arr_[i] : null_value;
}

// Item i of an array, for changes.
Json &Json::at(size_t i)
{
	return arr_.at(i);
}

// Add an item to the end of an array.
void Json::push(Json v)
{
	if (type_ == Null)
		type_ = Array;
	arr_.push_back(std::move(v));
}

// True if an object has the key.
bool Json::has(const std::string &key) const
{
	for (const auto &m : obj_)
		if (m.first == key)
			return true;
	return false;
}

// The value of a key of an object, or null.
const Json &Json::get(const std::string &key) const
{
	for (const auto &m : obj_)
		if (m.first == key)
			return m.second;
	return null_value;
}

// The value of a key of an object, for changes.
Json &Json::operator[](const std::string &key)
{
	if (type_ == Null)
		type_ = Object;
	for (auto &m : obj_)
		if (m.first == key)
			return m.second;
	obj_.emplace_back(key, Json());
	return obj_.back().second;
}

// Remove a key from an object.
void Json::erase(const std::string &key)
{
	for (auto it = obj_.begin(); it != obj_.end(); ++it)
		if (it->first == key) {
			obj_.erase(it);
			return;
		}
}

// Append s to out as a JSON string, with quotes.
void json_quote(std::string &out, const std::string &s)
{
	out += '"';
	for (unsigned char c : s) {
		switch (c) {
		case '"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if (c < 0x20 || c > 0x7E) {
				char buf[8];
				snprintf(buf, sizeof buf, "\\u%04x", c);
				out += buf;
			} else {
				out += char(c);
			}
		}
	}
	out += '"';
}

// Append the text of the value to out.  indent < 0: one line.
void Json::write(std::string &out, int indent, int depth) const
{
	auto newline = [&](int d) {
		if (indent < 0)
			return;
		out += '\n';
		out.append(size_t(indent * d), ' ');
	};
	switch (type_) {
	case Null: out += "null"; break;
	case Bool: out += num_ != 0 ? "true" : "false"; break;
	case Number: {
		char buf[40];
		if (std::isfinite(num_) && num_ == std::floor(num_) &&
		    std::fabs(num_) < 1e15)
			snprintf(buf, sizeof buf, "%.0f", num_);
		else if (std::isfinite(num_))
			snprintf(buf, sizeof buf, "%.6g", num_);
		else
			snprintf(buf, sizeof buf, "null");
		out += buf;
		break;
	}
	case String: json_quote(out, str_); break;
	case Array:
		out += '[';
		for (size_t k = 0; k < arr_.size(); k++) {
			if (k)
				out += indent < 0 ? ", " : ",";
			newline(depth + 1);
			arr_[k].write(out, indent, depth + 1);
		}
		if (!arr_.empty())
			newline(depth);
		out += ']';
		break;
	case Object:
		out += '{';
		for (size_t k = 0; k < obj_.size(); k++) {
			if (k)
				out += indent < 0 ? ", " : ",";
			newline(depth + 1);
			json_quote(out, obj_[k].first);
			out += ": ";
			obj_[k].second.write(out, indent, depth + 1);
		}
		if (!obj_.empty())
			newline(depth);
		out += '}';
		break;
	}
}

// The value as JSON text on one line.
std::string Json::dump() const
{
	std::string out;
	write(out, -1, 0);
	return out;
}

// The value as JSON text with indents, for files.
std::string Json::pretty(int indent) const
{
	std::string out;
	write(out, indent, 0);
	out += '\n';
	return out;
}

// Parse JSON text.  Throws std::runtime_error on bad text.
Json Json::parse(const std::string &text)
{
	Parser p{text};
	Json v = p.value(0);
	p.ws();
	if (p.i != text.size())
		p.fail("text after the value");
	return v;
}

} // namespace mtr
