#ifndef VALUE_H
#define VALUE_H
#include <charconv>
#include <string>
#include <variant>
#include <memory>
#include <vector>
#include "../semantic/Type.h"

inline std::string FormatFloat(double number)
{
	char buffer[64];
	auto result = std::to_chars(buffer, buffer + sizeof(buffer), number);
	std::string text(buffer, result.ptr);
	if (text.find_first_of(".enE") == std::string::npos) text += ".0";
	return text;
}

struct Object;

struct Value {
	std::variant<
		std::monostate,
		std::nullptr_t,
		long long,
		double,
		bool,
		std::string,
		std::shared_ptr<Object>
	> data;

	static Value Void() { 
		return Value{}; 
	}
	static Value Null() {
		Value r;
		r.data.emplace<std::nullptr_t>(nullptr);
		return r;
	}
	static Value Int(long long v) {
		Value r;
		r.data.emplace<long long>(v);
		return r;
	}
	static Value Float(double v) {
		Value r;
		r.data.emplace<double>(v);
		return r; 
	}
	static Value Bool(bool v) {
		Value r;
		r.data.emplace<bool>(v);
		return r; 
	}
	static Value String(std::string v) { 
		Value r;
		r.data.emplace<std::string>(std::move(v));
		return r; 
	}

	bool IsVoid() const { 
		return std::holds_alternative<std::monostate>(data); 
	}
	bool IsNull() const {
		return std::holds_alternative<std::nullptr_t>(data);
	}
	bool IsInt() const { 
		return std::holds_alternative<long long>(data); 
	}
	bool IsFloat() const { 
		return std::holds_alternative<double>(data); 
	}
	bool IsBool() const { 
		return std::holds_alternative<bool>(data); 
	}
	bool IsString() const { 
		return std::holds_alternative<std::string>(data); 
	}

	long long AsInt() const { 
		return std::get<long long>(data); 
	}
	double AsFloat() const { 
		return std::get<double>(data); 
	}
	bool AsBool() const {
		return std::get<bool>(data); 
	}
	const std::string& AsString() const {
		return std::get<std::string>(data); 
	}

	static Value FromObject(std::shared_ptr<Object> o)
	{
		Value r;
		r.data.emplace<std::shared_ptr<Object>>(std::move(o));
		return r;
	}

	bool IsObject() const
	{
		return std::holds_alternative<std::shared_ptr<Object>>(data);
	}

	const std::shared_ptr<Object>& AsObject() const
	{
		return std::get<std::shared_ptr<Object>>(data);
	}

	std::string ToString() const;
};

struct Object {
	const Type* type = nullptr;
	std::vector<Value> fields;
	std::shared_ptr<void> native;
};

inline std::string Value::ToString() const
{
	if (IsNull())
		return "null";
	if (IsInt())
		return std::to_string(AsInt());

	if (IsFloat())
		return FormatFloat(AsFloat());

	if (IsBool())
		return AsBool() ? "true" : "false";

	if (IsString())
		return AsString();

	if (IsObject()) {
		const Object& object = *AsObject();
		if (object.type->kind != TypeKind::Struct)
			return "<" + object.type->name + ">";

		std::string text = object.type->name + "(";
		for (std::size_t i = 0; i < object.fields.size(); i++) {
			if (i > 0)
				text += ", ";

			text += object.fields[i].ToString();
		}
		return text + ")";
	}
	return "";
}

#endif // !VALUE_H