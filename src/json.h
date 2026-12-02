// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// json.h - a small JSON value, parser and writer.
//
// The agent protocol and the profile, matrix and result files use JSON.
// Strings are byte strings.  The writer escapes each byte below 0x20 and
// each byte above 0x7E as \u00XX, so that the raw bytes of a modem
// (Latin-1) go through without changes.  The parser turns \u00XX back
// into one byte, and a higher code point into UTF-8.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace mtr {

class Json {
public:
	enum Type { Null, Bool, Number, String, Array, Object };

	// A null value.
	Json() = default;
	// A boolean value.
	Json(bool b) : type_(Bool), num_(b ? 1 : 0) {}
	// A number value.
	Json(double n) : type_(Number), num_(n) {}
	// A number value from an integer.
	Json(int n) : type_(Number), num_(n) {}
	// A number value from a long integer.
	Json(long n) : type_(Number), num_(double(n)) {}
	// A number value from a long long integer.
	Json(long long n) : type_(Number), num_(double(n)) {}
	// A number value from an unsigned integer.
	Json(unsigned n) : type_(Number), num_(n) {}
	// A number value from an unsigned long integer.
	Json(unsigned long n) : type_(Number), num_(double(n)) {}
	// A number value from an unsigned long long integer.
	Json(unsigned long long n) : type_(Number), num_(double(n)) {}
	// A string value.
	Json(const char *s) : type_(String), str_(s) {}
	// A string value.
	Json(std::string s) : type_(String), str_(std::move(s)) {}
	// An array of strings.
	Json(const std::vector<std::string> &v);

	// An empty array.
	static Json array();
	// An empty object.
	static Json object();

	// The type of the value.
	Type type() const { return type_; }
	// True if the value is null.
	bool is_null() const { return type_ == Null; }
	// True if the value is an object.
	bool is_object() const { return type_ == Object; }
	// True if the value is an array.
	bool is_array() const { return type_ == Array; }
	// True if the value is a string.
	bool is_string() const { return type_ == String; }
	// True if the value is a number.
	bool is_number() const { return type_ == Number; }

	// The boolean value: false for null, 0 and "".
	bool as_bool() const;
	// The number value, or def if the value is not a number.
	double as_number(double def = 0) const;
	// The number value as an integer, or def.
	long long as_int(long long def = 0) const;
	// The string value, or def if the value is not a string.
	const std::string &as_string() const;
	// The string value, or def if the value is not a string.
	std::string as_string(const std::string &def) const;

	// The number of items of an array or an object.
	size_t size() const;
	// Item i of an array.
	const Json &operator[](size_t i) const;
	// Item i of an array (an int, so that [0] is not a null key).
	const Json &operator[](int i) const { return (*this)[size_t(i)]; }
	// Item i of an array, for changes.
	Json &operator[](int i) { return at(size_t(i)); }
	// Item i of an array, for changes.
	Json &at(size_t i);
	// Add an item to the end of an array.
	void push(Json v);
	// The items of an array.
	const std::vector<Json> &items() const { return arr_; }

	// True if an object has the key.
	bool has(const std::string &key) const;
	// The value of a key of an object, or null.
	const Json &get(const std::string &key) const;
	// The value of a key of an object, for changes.  Adds the key if it
	// is not there.  A null value becomes an object first.
	Json &operator[](const std::string &key);
	// The value of a key of an object, for changes.
	Json &operator[](const char *key) { return (*this)[std::string(key)]; }
	// Remove a key from an object.
	void erase(const std::string &key);
	// The keys and the values of an object, in the order of insertion.
	const std::vector<std::pair<std::string, Json>> &members() const
	{
		return obj_;
	}

	// The value as JSON text on one line.
	std::string dump() const;
	// The value as JSON text with indents, for files.
	std::string pretty(int indent = 2) const;

	// Parse JSON text.  Throws std::runtime_error on bad text.
	static Json parse(const std::string &text);

private:
	// Append the text of the value to out.  indent < 0: one line.
	void write(std::string &out, int indent, int depth) const;

	Type type_ = Null;
	double num_ = 0;
	std::string str_;
	std::vector<Json> arr_;
	std::vector<std::pair<std::string, Json>> obj_;
};

// Append s to out as a JSON string, with quotes.
void json_quote(std::string &out, const std::string &s);

} // namespace mtr
