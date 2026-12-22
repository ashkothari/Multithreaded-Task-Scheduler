#include "workloads.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <random>
#include <stdexcept>

namespace scheduler {
namespace {

std::uint64_t text_hash(std::uint64_t hash, const unsigned char* data, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) { hash ^= data[i]; hash *= 1099511628211ULL; }
    return hash;
}

std::string lowercase(std::string value) {
    for (char& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

} // namespace

WorkResult run_workload(const Task& task) {
    WorkResult result;
    if (task.type == WorkloadType::text_processing) {
        std::ifstream input(task.input_path, std::ios::binary);
        if (!input) throw std::runtime_error("cannot open text workload file: " + task.input_path.string());
        const std::string needle = lowercase(task.keyword);
        std::array<char, 64 * 1024> buffer{};
        std::string overlap;
        bool inside_word = false;
        bool saw_byte = false;
        char last_byte{};
        result.checksum = 1469598103934665603ULL;
        while (input) {
            input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const auto count = static_cast<std::size_t>(input.gcount());
            if (!count) break;
            saw_byte = true;
            last_byte = buffer[count - 1];
            result.checksum = text_hash(result.checksum, reinterpret_cast<const unsigned char*>(buffer.data()), count);
            for (std::size_t i = 0; i < count; ++i) {
                const auto c = static_cast<unsigned char>(buffer[i]);
                if (c == '\n') ++result.lines;
                if (std::isspace(c)) inside_word = false;
                else if (!inside_word) { ++result.words; inside_word = true; }
            }
            if (!needle.empty()) {
                const std::string combined = overlap + std::string(buffer.data(), count);
                const auto normalized = lowercase(combined);
                for (std::size_t at = 0; (at = normalized.find(needle, at)) != std::string::npos; at += needle.size())
                    ++result.keyword_matches;
                const auto overlap_size = needle.size() - 1;
                overlap = combined.size() > overlap_size ? combined.substr(combined.size() - overlap_size) : combined;
            }
        }
        if (input.bad()) throw std::runtime_error("failed reading text workload file");
        if (saw_byte && last_byte != '\n') ++result.lines;
        return result;
    }
    if (task.type == WorkloadType::array_sorting) {
        if (task.dimension > 20'000'000) throw std::invalid_argument("array length exceeds safe limit 20000000");
        std::mt19937_64 random(task.random_seed);
        std::vector<std::int64_t> values(static_cast<std::size_t>(task.dimension));
        for (auto& value : values) value = static_cast<std::int64_t>(random());
        std::sort(values.begin(), values.end());
        if (!std::is_sorted(values.begin(), values.end())) throw std::runtime_error("array sort verification failed");
        std::uint64_t hash = 1469598103934665603ULL;
        for (const auto value : values) hash = text_hash(hash, reinterpret_cast<const unsigned char*>(&value), sizeof(value));
        result.checksum = hash;
        return result;
    }
    if (task.type == WorkloadType::matrix_multiplication) {
        const auto n = static_cast<std::size_t>(task.dimension);
        if (n > 512) throw std::invalid_argument("matrix dimension exceeds safe limit 512");
        std::mt19937_64 random(task.random_seed);
        std::vector<std::uint64_t> left(n * n), right(n * n);
        for (auto& value : left) value = random() % 10;
        for (auto& value : right) value = random() % 10;
        const auto product = multiply_matrices(left, right, n);
        std::uint64_t hash = 1469598103934665603ULL;
        for (const auto value : product) hash = text_hash(hash, reinterpret_cast<const unsigned char*>(&value), sizeof(value));
        result.checksum = hash;
        return result;
    }
    if (task.type == WorkloadType::file_checksum) {
        result.checksum = crc32_file(task.input_path);
        return result;
    }
    throw std::invalid_argument("unknown workload type");
}

void ensure_synthetic_files(const std::filesystem::path& directory, std::uint64_t dataset_seed) {
    std::filesystem::create_directories(directory);
    const std::array<std::size_t, 5> sizes{4096, 65536, 262144, 1048576, 4194304};
    bool same_dataset = false;
    {
        std::ifstream marker(directory / ".dataset_seed");
        std::uint64_t previous_seed{};
        same_dataset = static_cast<bool>(marker >> previous_seed) && previous_seed == dataset_seed;
    }
    const std::string sentence = "Synthetic input " + std::to_string(dataset_seed) +
        ". A deterministic heterogeneous scheduler workload. Machine learning can predict execution time.\n";
    for (const auto size : sizes) {
        const auto path = directory / ("input_" + std::to_string(size) + ".txt");
        if (same_dataset && std::filesystem::exists(path) && std::filesystem::file_size(path) == size) continue;
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (!output) throw std::runtime_error("cannot generate synthetic file: " + path.string());
        std::string contents;
        contents.reserve(size);
        while (contents.size() + sentence.size() <= size) contents += sentence;
        contents.append(size - contents.size(), 'x');
        output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        if (!output) throw std::runtime_error("failed writing synthetic file: " + path.string());
    }
    std::ofstream marker(directory / ".dataset_seed", std::ios::trunc);
    marker << dataset_seed << '\n';
    if (!marker) throw std::runtime_error("failed writing synthetic dataset seed marker");
}

std::vector<Task> make_mixed_workload_batch(const std::filesystem::path& directory, std::uint64_t seed,
                                            WorkloadDistribution distribution) {
    ensure_synthetic_files(directory, seed);
    const std::array<std::size_t, 5> byte_sizes{4096, 65536, 262144, 1048576, 4194304};
    const std::array<std::uint64_t, 5> sort_sizes{5000, 20000, 50000, 100000, 200000};
    const std::array<std::uint64_t, 5> matrix_sizes{12, 24, 48, 64, 80};
    const std::vector<std::size_t> balanced_indices{0, 1, 2, 3, 4};
    const std::vector<std::size_t> long_heavy_indices{0, 1, 2, 3, 4, 4, 4, 4};
    const auto& selected = distribution == WorkloadDistribution::long_heavy ? long_heavy_indices : balanced_indices;
    std::vector<Task> tasks;
    tasks.reserve(selected.size() * 4);
    std::uint64_t id = 1;
    for (const auto i : selected) {
        const auto file = directory / ("input_" + std::to_string(byte_sizes[i]) + ".txt");
        Task text; text.id = id++; text.name = "text"; text.type = WorkloadType::text_processing;
        text.input_path = file; text.input_size_bytes = byte_sizes[i]; text.keyword = "machine learning"; text.random_seed = seed + text.id;
        tasks.push_back(text);
        Task checksum; checksum.id = id++; checksum.name = "checksum"; checksum.type = WorkloadType::file_checksum;
        checksum.input_path = file; checksum.input_size_bytes = byte_sizes[i]; checksum.random_seed = seed + checksum.id;
        tasks.push_back(checksum);
        Task sorting; sorting.id = id++; sorting.name = "sort"; sorting.type = WorkloadType::array_sorting;
        sorting.dimension = sort_sizes[i]; sorting.input_size_bytes = sort_sizes[i] * sizeof(std::int64_t); sorting.random_seed = seed + sorting.id;
        tasks.push_back(sorting);
        Task matrix; matrix.id = id++; matrix.name = "matrix"; matrix.type = WorkloadType::matrix_multiplication;
        matrix.dimension = matrix_sizes[i]; matrix.input_size_bytes = 2 * matrix_sizes[i] * matrix_sizes[i] * sizeof(std::uint64_t); matrix.random_seed = seed + matrix.id;
        tasks.push_back(matrix);
    }
    return tasks;
}

std::vector<std::uint64_t> multiply_matrices(const std::vector<std::uint64_t>& left,
                                             const std::vector<std::uint64_t>& right,
                                             std::size_t dimension) {
    if (left.size() != dimension * dimension || right.size() != dimension * dimension)
        throw std::invalid_argument("matrix storage does not match dimension");
    std::vector<std::uint64_t> product(dimension * dimension, 0);
    for (std::size_t row = 0; row < dimension; ++row)
        for (std::size_t k = 0; k < dimension; ++k)
            for (std::size_t col = 0; col < dimension; ++col)
                product[row * dimension + col] += left[row * dimension + k] * right[k * dimension + col];
    return product;
}

std::uint32_t crc32_file(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open checksum file: " + file.string());
    std::uint32_t crc = 0xFFFFFFFFU;
    std::array<unsigned char, 64 * 1024> buffer{};
    while (input) {
        input.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
        for (std::streamsize i = 0; i < input.gcount(); ++i) {
            crc ^= buffer[static_cast<std::size_t>(i)];
            for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1U) ^ ((crc & 1U) ? 0xEDB88320U : 0U);
        }
    }
    if (input.bad()) throw std::runtime_error("failed reading checksum file");
    return crc ^ 0xFFFFFFFFU;
}

} // namespace scheduler
