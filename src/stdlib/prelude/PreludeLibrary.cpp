#include "PreludeLibrary.h"
#include "../../runtime/NativeLibrary.h"
#include "../../semantic/TypeTable.h"
#include "../../runtime/Value.h"

#include "PreludeNative.h"

void RegisterPreludeLibrary(NativeRegistry& registry, TypeTable& types) {
    NativeLibrary prelude(registry, types, "prelude", "\"stdlib/prelude/PreludeNative.h\"", "bytevite::prelude::");

    prelude.Function("print", static_cast<void(*)(long long)>(bytevite::prelude::print));
    prelude.Function("print", static_cast<void(*)(double)>(bytevite::prelude::print));
    prelude.Function("print", static_cast<void(*)(bool)>(bytevite::prelude::print));
    prelude.Function("print", static_cast<void(*)(const std::string&)>(bytevite::prelude::print));
    prelude.Function("print", static_cast<void(*)()>(bytevite::prelude::print));

    prelude.Function("write", static_cast<void(*)(long long)>(bytevite::prelude::write));
    prelude.Function("write", static_cast<void(*)(double)>(bytevite::prelude::write));
    prelude.Function("write", static_cast<void(*)(bool)>(bytevite::prelude::write));
    prelude.Function("write", static_cast<void(*)(const std::string&)>(bytevite::prelude::write));

    prelude.Function("ask", static_cast<std::string(*)()>(bytevite::prelude::ask));
    prelude.Function("ask", static_cast<std::string(*)(const std::string&)>(bytevite::prelude::ask));
    prelude.Function("askInt", static_cast<long long(*)()>(bytevite::prelude::askInt));
    prelude.Function("askInt", static_cast<long long(*)(const std::string&)>(bytevite::prelude::askInt));
    prelude.Function("askFloat", static_cast<double(*)()>(bytevite::prelude::askFloat));
    prelude.Function("askFloat", static_cast<double(*)(const std::string&)>(bytevite::prelude::askFloat));
    prelude.Function("askBool", static_cast<bool(*)()>(bytevite::prelude::askBool));
    prelude.Function("askBool", static_cast<bool(*)(const std::string&)>(bytevite::prelude::askBool));

    prelude.Function("toString", static_cast<std::string(*)(long long)>(bytevite::prelude::toString));
    prelude.Function("toString", static_cast<std::string(*)(double)>(bytevite::prelude::toString));
    prelude.Function("toString", static_cast<std::string(*)(bool)>(bytevite::prelude::toString));
    prelude.Function("toString", static_cast<std::string(*)(const std::string&)>(bytevite::prelude::toString));

    prelude.Function("parseInt", static_cast<long long(*)(const std::string&)>(bytevite::prelude::parseInt));
    prelude.Function("parseFloat", static_cast<double(*)(const std::string&)>(bytevite::prelude::parseFloat));
    prelude.Function("parseBool", static_cast<bool(*)(const std::string&)>(bytevite::prelude::parseBool));
}