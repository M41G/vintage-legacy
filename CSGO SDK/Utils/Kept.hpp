#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

// puts a piece of memory back as it was at the end of the scope
class Kept {
public:
	Kept(void* at, size_t size) : m_at(at), m_saved(static_cast<uint8_t*>(at), static_cast<uint8_t*>(at) + size) {}
	~Kept() { std::memcpy(m_at, m_saved.data(), m_saved.size()); }
	Kept(const Kept&) = delete;
	Kept& operator=(const Kept&) = delete;

private:
	void* m_at;
	std::vector<uint8_t> m_saved;
};
