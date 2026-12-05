#include "storage/storage.hpp"
#include <limits>
#include <stdexcept> 
#include <utility> 
namespace storage {
Item Storage::Create(std::string name, int value) {
  std::lock_guard lock(mutex_);
  if (next_id_ == 0) { 
    throw std::overflow_error("Item identifiers exhausted"); 
  } 
  Item item{next_id_, name, value, 1};
  items_.emplace(item.id, item);
  next_id_++;
  return item;
}
std::optional<Item> Storage::Get(unsigned int id)const {
  std::lock_guard lock(mutex_);
  auto it = items_.find(id);
  if (it == items_.end()) {
    return std::nullopt;
  }
  return it->second;
}
std::vector<Item> Storage::List(std::size_t offset,
                                std::size_t limit)const {
  std::lock_guard lock(mutex_);
  std::vector<Item> result;
  auto it = items_.begin();
  while (it != items_.end() && offset > 0) {
    it++;
    offset--;
  }
  while (it != items_.end() && result.size() < limit) {
    result.push_back(it->second);
    it++;
  }
  return result;
}
Result Storage::Update(unsigned int id, std::optional<std::string> name,
                       std::optional<int> value, 
                       std::optional<unsigned int> version) {
  std::lock_guard lock(mutex_);
  auto it = items_.find(id);
  if (it == items_.end()) {
    return Result{Status::NotFound};
  }
  if (version && *version != it->second.version) {
    return Result{Status::Conflict};
  }
  if (it->second.version == std::numeric_limits<unsigned int>::max()) { 
    return Result{Status::Overflow}; 
  } 
  Item &item = it->second;
  if (name) {
    item.name = std::move(*name);
  }

  if (value) {
    item.value = *value;
  }
  item.version++;
  return Result{Status::Ok, item};
}
bool Storage::Delete(unsigned int id) {
  std::lock_guard lock(mutex_);
  return items_.erase(id) != 0;
}
Result Storage::Increment(unsigned int id, int delta) { 
  std::lock_guard lock(mutex_);
  auto it = items_.find(id);
  if (it == items_.end()) {
    return Result{Status::NotFound};
  }
  if (it->second.version == std::numeric_limits<unsigned int>::max()) { 
    return Result{Status::Overflow}; 
  } 
  Item &item = it->second;
  if ((delta > 0 &&
       item.value > std::numeric_limits<int>::max() - delta) || 
      (delta < 0 && 
       item.value < std::numeric_limits<int>::min() - delta)) { 
    return Result{Status::Overflow};
  }
item.value += delta;
item.version++;
return Result{Status::Ok, item};
}

} // namespace storage

// namespace storage
