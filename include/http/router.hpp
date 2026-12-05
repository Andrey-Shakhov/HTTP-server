#pragma once
#include "request.hpp"
#include "response.hpp"
#include "storage/storage.hpp" 
namespace http {

class Router {
public:
    explicit Router(storage::Storage& storage); 
    [[nodiscard]] Response Handle(const Request& request) const;

private: 
    Response DispatchItems(const Request& request) const; 
    Response HandleItems(const Request& request) const; 
    Response HandleItem(const Request& request, unsigned int id, bool increment) const; 
    storage::Storage& storage_; 
};
}