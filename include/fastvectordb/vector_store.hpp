#ifndef FASTVECTORDB_VECTOR_STORE_HPP
#define FASTVECTORDB_VECTOR_STORE_HPP

#include <cstddef>
#include <vector> // If necessary for storages
#include <cstdint> // Required for std::uint64_t to work
#include <utility>
#include <shared_mutex> // New addition

// VectorStore class header will be implemented here.

namespace fastvectordb {
// 1. A constructor known as VectorStore with size_t dimension as parameter
// explicit VectorStore(std::size_t dimension, std::size_t initial_capacity = 0);
class VectorStore {
public:
	explicit VectorStore(std::size_t dimension,
			     std::size_t initial_capacity = 0);

	// Getters
	std::size_t dimension() const;
	std::size_t size() const;

	// Insertion Method
	void insert(std::uint64_t id, const std::vector<float> &vec);

	// Accessors for the SIMD and Query Engine
	const float *get_vector(std::size_t index) const;
	const float *data() const;
	const std::vector<std::uint64_t> &ids() const;

	// k-Nearest neighbor similarity search
	[[nodiscard]] std::vector<std::pair<std::uint64_t, float>>
	search_knn(const std::vector<float> &query, std::size_t k) const;

private:
	// Updated with current get_vector()/data() bodies, unlocked
	const float *get_vector_unlocked(std::size_t index) const;
	const float *data_unlocked() const;
	// Mutex lock needed for internal modification
	mutable std::shared_mutex mutex_;
	std::size_t dimension_;
	std::vector<float> data_;
	std::vector<std::uint64_t> ids_;
};
}

#endif // FASTVECTORDB_VECTOR_STORE_HPP

/*
 * Variables used:
 *  explicit
 *  std::size_t (due to not using the namespace std;)
 *  namespace
 *  class with public and private declared
 */