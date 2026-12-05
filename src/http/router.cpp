#include "http/router.hpp"
#include <nlohmann/json.hpp> 
#include <charconv> 
#include <cstddef> 
#include <cstdint> 
#include <exception> 
#include <limits> 
#include <optional> 
#include <stdexcept> 
#include <string> 
#include <string_view> 
#include <system_error> 
#include <utility> 

namespace http {
namespace { 
using Json = nlohmann::json; 

Response JsonResponse(int status, const Json& body) { 
    return Response::Json(status, body.dump()); 
} 
 
Response ErrorResponse(int status, std::string_view message) { 
    return JsonResponse(status, Json{{"error", std::string(message)}}); 
} 
 
Response MethodNotAllowed(std::string_view allowed) { 
    Response response = ErrorResponse(405, "Method Not Allowed"); 
    response.headers["Allow"] = std::string(allowed); 
    return response; 
} 
 
Json ItemToJson(const storage::Item& item) { 
    return Json{ 
        {"id", item.id}, 
        {"name", item.name}, 
        {"value", item.value}, 
        {"version", item.version} 
    }; 
} 
 
Response StorageResponse(const storage::Result& result) { 
    switch (result.status) { 
        case storage::Status::Ok: 
            if (!result.item) { 
                return ErrorResponse(500, "Storage returned no item"); 
            } 
            return JsonResponse(200, ItemToJson(*result.item)); 
        case storage::Status::NotFound: 
            return ErrorResponse(404, "Item not found"); 
        case storage::Status::Conflict: 
            return ErrorResponse(409, "Version conflict"); 
        case storage::Status::Overflow: 
            return ErrorResponse(400, "Value or version overflow"); 
    } 
    return ErrorResponse(500, "Unknown storage status"); 
} 
 
template <typename T> 
T ParseUnsigned(std::string_view text) { 
    if (text.empty()) { 
        throw std::invalid_argument("Expected an unsigned integer"); 
    } 
    T number = 0; 
    const auto [end, error] = std::from_chars( 
        text.data(), text.data() + text.size(), number 
    ); 
    if (error != std::errc{} || end != text.data() + text.size()) { 
        throw std::invalid_argument("Invalid unsigned integer"); 
    } 
    return number; 
} 
 
struct Pagination { 
    std::size_t offset = 0; 
    std::size_t limit = 100; 
}; 
 
Pagination ParsePagination(std::string_view query) { 
    Pagination pagination; 
    bool offset_seen = false; 
    bool limit_seen = false; 
 
    while (!query.empty()) { 
        const auto separator = query.find('&'); 
        const auto parameter = query.substr(0, separator); 
        const auto equals = parameter.find('='); 
        if (equals == std::string_view::npos) { 
            throw std::invalid_argument("Expected query parameter=value"); 
        } 
        const auto name = parameter.substr(0, equals); 
        const auto value = parameter.substr(equals + 1); 
 
        if (name == "offset") { 
            if (offset_seen) { 
                throw std::invalid_argument("Duplicate offset"); 
            } 
            pagination.offset = ParseUnsigned<std::size_t>(value); 
            offset_seen = true; 
        } else if (name == "limit") { 
            if (limit_seen) { 
                throw std::invalid_argument("Duplicate limit"); 
            } 
            pagination.limit = ParseUnsigned<std::size_t>(value); 
            limit_seen = true; 
        } else { 
            throw std::invalid_argument("Unknown query parameter"); 
        } 
        if (separator == std::string_view::npos) { 
            break; 
        } 
        query.remove_prefix(separator + 1); 
        if (query.empty()) { 
            throw std::invalid_argument("Empty query parameter"); 
        } 
    } 
    return pagination; 
} 
 
Json ParseBody(const Request& request) { 
    Json body = Json::parse(request.body); 
    if (!body.is_object()) { 
        throw std::invalid_argument("JSON body must be an object"); 
    } 
    return body; 
} 
 
std::string ReadName(const Json& value) { 
    if (!value.is_string()) { 
        throw std::invalid_argument("name must be a string"); 
    } 
    return value.get<std::string>(); 
} 
 
std::int64_t ReadInteger(const Json& value, std::int64_t minimum, 
                         std::int64_t maximum) { 
    if (value.is_number_unsigned()) { 
        const auto number = value.get<std::uint64_t>(); 
        if (number > static_cast<std::uint64_t>(maximum)) { 
            throw std::invalid_argument("Integer is out of range"); 
        } 
        const auto signed_number = static_cast<std::int64_t>(number); 
        if (signed_number < minimum) { 
            throw std::invalid_argument("Integer is out of range"); 
        } 
        return signed_number; 
    } 
    if (!value.is_number_integer()) { 
        throw std::invalid_argument("Expected an integer"); 
    } 
    const auto number = value.get<std::int64_t>(); 
    if (number < minimum || number > maximum) { 
        throw std::invalid_argument("Integer is out of range"); 
    } 
    return number; 
} 
 
int ReadValue(const Json& value) { 
    return static_cast<int>(ReadInteger( 
        value, std::numeric_limits<int>::min(), std::numeric_limits<int>::max() 
    )); 
} 
 
std::optional<unsigned int> ReadVersion(const Json& body) { 
    if (!body.contains("version")) { 
        return std::nullopt; 
    } 
    return static_cast<unsigned int>(ReadInteger( 
        body.at("version"), 1, std::numeric_limits<unsigned int>::max() 
    )); 
} 
}  // namespace 
 
Router::Router(storage::Storage& storage) : storage_(storage) {} 
 
Response Router::Handle(const Request& request) const {
    if (request.path != "/health") {
        return DispatchItems(request); 
    }

    if (request.method != "GET") {
        Response response = Response::Json(
                405,
                R"({"error":"Method Not Allowed"})"
        );

        response.headers.emplace("Allow", "GET");

        return response;
    }

    return Response::Json(
            200,
            R"({"status":"ok"})"
    );
}

 
Response Router::DispatchItems(const Request& request) const { 
    try { 
        const std::string_view path = request.path; 
        if (path == "/items") { 
            return HandleItems(request); 
        } 
        constexpr std::string_view prefix = "/items/"; 
        if (!path.starts_with(prefix)) { 
            return ErrorResponse(404, "Route not found"); 
        } 
        auto remainder = path.substr(prefix.size()); 
        const auto slash = remainder.find('/'); 
        bool increment = false; 
        if (slash != std::string_view::npos) { 
            if (remainder.substr(slash) != "/increment") { 
                return ErrorResponse(404, "Route not found"); 
            } 
            increment = true; 
            remainder = remainder.substr(0, slash); 
        } 
        const auto id = ParseUnsigned<unsigned int>(remainder); 
        if (id == 0) { 
            return ErrorResponse(400, "id must be positive"); 
        } 
        return HandleItem(request, id, increment); 
    } catch (const Json::exception&) { 
        return ErrorResponse(400, "Invalid JSON or missing required field"); 
    } catch (const std::invalid_argument& error) { 
        return ErrorResponse(400, error.what()); 
    } catch (const std::exception&) { 
        return ErrorResponse(500, "Internal Server Error"); 
    } 
}
 
Response Router::HandleItems(const Request& request) const { 
    if (request.method == "GET") { 
        const Pagination pagination = ParsePagination(request.query); 
        const auto items = storage_.List(pagination.offset, pagination.limit); 
        Json body = Json::array(); 
        for (const auto& item : items) { 
            body.push_back(ItemToJson(item)); 
        } 
        return JsonResponse(200, body); 
    } 
    if (request.method == "POST") { 
        const Json body = ParseBody(request); 
        std::string name = ReadName(body.at("name")); 
        const int value = ReadValue(body.at("value")); 
        const auto item = storage_.Create(std::move(name), value); 
        return JsonResponse(201, ItemToJson(item)); 
    } 
    return MethodNotAllowed("GET, POST"); 
} 
 
Response Router::HandleItem(const Request& request, unsigned int id, 
                            bool increment) const { 
    if (increment) { 
        if (request.method != "POST") { 
            return MethodNotAllowed("POST"); 
        } 
        const Json body = ParseBody(request); 
        const int delta = ReadValue(body.at("delta")); 
        return StorageResponse(storage_.Increment(id, delta)); 
    } 
    if (request.method == "GET") { 
        const auto item = storage_.Get(id); 
        if (!item) { 
            return ErrorResponse(404, "Item not found"); 
        } 
        return JsonResponse(200, ItemToJson(*item)); 
    } 
    if (request.method == "DELETE") { 
        if (!storage_.Delete(id)) { 
            return ErrorResponse(404, "Item not found"); 
        } 
        Response response; 
        response.status = 204; 
        return response; 
    } 
    if (request.method == "PUT" || request.method == "PATCH") { 
        const Json body = ParseBody(request); 
        std::optional<std::string> name; 
        std::optional<int> value; 
        if (request.method == "PUT") { 
            name = ReadName(body.at("name")); 
            value = ReadValue(body.at("value")); 
        } else { 
            if (body.contains("name")) { 
                name = ReadName(body.at("name")); 
            } 
            if (body.contains("value")) { 
                value = ReadValue(body.at("value")); 
            } 
            if (!name && !value) { 
                return ErrorResponse(400, "PATCH must contain name or value"); 
            } 
        } 
        const auto version = ReadVersion(body); 
        return StorageResponse(storage_.Update(id, std::move(name), value, version)); 
    } 
    return MethodNotAllowed("GET, PUT, PATCH, DELETE"); 
} 
} 
 