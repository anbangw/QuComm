#include "benchmarks.hpp"
#include "dqc/compiler/qucomm.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <numeric>
#include <sstream>
#include <thread>

namespace {
using namespace dqc;
namespace fs = std::filesystem;
constexpr Id nodes = 8, data = 40, columns = 4;
constexpr std::array<std::string_view, 5> families{"xor", "rca", "xorr", "qft", "grover"};
constexpr std::array<Id, 3> sizes{100, 200, 300}, ports{1, 3, 5};

struct Case {
    std::string_view family;
    Id qubits, ports;
    std::string name() const {
        return std::string(family) + '-' + std::to_string(qubits) + "-p" + std::to_string(ports);
    }
};
struct Field {
    std::string_view name;
    std::string value;
    bool text = false;
    bool include_in_csv = true;
};
struct Row {
    std::vector<Field> fields;
    std::uint64_t epr = 0;
};

template <class T> std::string number(T value) {
    std::ostringstream out;
    out << std::setprecision(17) << value;
    return out.str();
}
std::string array(const std::vector<Id>& values) {
    std::ostringstream out;
    out << '[';
    for (size_t i = 0; i < values.size(); ++i)
        out << (i ? "," : "") << values[i];
    return out.str() + ']';
}

Row measure(const Case& item) {
    const auto circuit = benchmark(item.family, item.qubits);
    auto device = Device::network(std::vector<Id>(nodes, data), std::vector<Id>(nodes, item.ports),
                                  "mesh", columns);
    device.buffers.assign(nodes, 0);
    const auto mapping = contiguous(item.qubits, device);
    CompileOptions options;
    options.level = Level::L3;
    options.objective = Objective::Epr;
    options.oee = options.label_nodes = options.trace = true;
    options.iterations = item.family == "grover" ? 1000 : 1;
    options.approximation.enabled = true;
    options.approximation.error_budget = std::ldexp(1., -140);

    auto pipeline = qucomm_pipeline(options.level);
    if (item.family == "xorr")
        pipeline.enable(Pass::GroupedControls);
    const auto start = std::chrono::steady_clock::now();
    const auto r = compile_pipeline(circuit, device, mapping, pipeline, options);
    const auto elapsed = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    return {{{"family", std::string(item.family), true},
             {"qubits", number(item.qubits)},
             {"ports", number(item.ports)},
             {"nodes", number(nodes)},
             {"data_per_node", number(data)},
             {"topology", "mesh", true},
             {"columns", number(columns)},
             {"level", "3"},
             {"mapping", "oee", true},
             {"label_nodes", "true"},
             {"objective", "epr", true, false},
             {"iterations", number(r.iterations)},
             {"epr", number(r.metrics.epr())},
             {"cat_epr", number(r.metrics.cat)},
             {"tp_epr", number(r.metrics.tp)},
             {"input_gates", number(r.input_gates)},
             {"input_cx", number(r.input_cx)},
             {"remote_cx", number(r.remote_cx)},
             {"placed_remote_cx", number(r.placed_remote_cx)},
             {"effective_input_gates", number(r.effective_input_gates)},
             {"effective_input_cx", number(r.effective_input_cx)},
             {"removed_rotations", number(r.removed_rotations)},
             {"removed_controlled_rotations", number(r.removed_controlled_rotations)},
             {"approximation_budget", number(r.approximation_budget)},
             {"approximation_error_bound", number(r.approximation_error_bound)},
             {"remote_swaps", number(r.metrics.swaps)},
             {"latency_cx", number(r.metrics.latency / 10.)},
             {"router", std::string(r.router), true},
             {"buffer_plan", std::string(r.buffer_plan), true},
             {"placement", array(r.placement)},
             {"final_nodes", array(r.final_nodes)},
             {"buffers", array(r.buffers)},
             {"compile_ms", number(elapsed)}},
            r.metrics.epr()};
}

void csv_cell(std::ostream& out, std::string_view value) {
    if (value.find_first_of(",\"\r\n") == std::string_view::npos) {
        out << value;
        return;
    }
    out << '"';
    for (char c : value) {
        if (c == '"')
            out << '"';
        out << c;
    }
    out << '"';
}
void publish(const fs::path& output, const std::vector<Case>& cases, const std::vector<Row>& rows) {
    fs::create_directories(output / "runs");
    std::ofstream csv(output / "results.csv");
    size_t csv_column = 0;
    for (const auto& field : rows.front().fields)
        if (field.include_in_csv)
            csv << (csv_column++ ? "," : "") << field.name;
    csv << '\n';
    for (size_t row = 0; row < rows.size(); ++row) {
        std::ofstream json(output / "runs" / (cases[row].name() + ".json"));
        json << "{\n";
        const auto& fields = rows[row].fields;
        csv_column = 0;
        for (size_t i = 0; i < fields.size(); ++i) {
            if (fields[i].include_in_csv) {
                if (csv_column++)
                    csv << ',';
                csv_cell(csv, fields[i].value);
            }
            json << "  \"" << fields[i].name << "\": ";
            if (fields[i].text)
                json << std::quoted(fields[i].value);
            else
                json << fields[i].value;
            json << (i + 1 == fields.size() ? "\n" : ",\n");
        }
        csv << '\n';
        json << "}\n";
        json.close();
    }
    csv.close();
}
} // namespace

int main(int argc, char** argv) {
    unsigned jobs = 3;
    fs::path output = "build/qucomm_examples";
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag = argv[i];
        if (flag == "--help") {
            std::cout << "Usage: qucomm_examples_runner [--jobs N] [--output DIRECTORY]\n";
            return 0;
        }
        const std::string_view value = argv[++i];
        if (flag == "--output") {
            output = value;
        } else {
            std::from_chars(value.data(), value.data() + value.size(), jobs);
        }
    }
    std::vector<Case> cases;
    for (auto family : families)
        for (Id size : sizes)
            for (Id port : ports)
                cases.push_back({family, size, port});
    std::vector<size_t> order(cases.size());
    std::iota(order.begin(), order.end(), 0);
    std::vector<Row> rows(cases.size());
    std::atomic<size_t> next{0};
    std::atomic<bool> failed{false};
    std::exception_ptr failure;
    std::mutex lock;
    size_t finished = 0;
    jobs = std::min<unsigned>(jobs, unsigned(cases.size()));
    std::cout << "Running " << cases.size() << " QuComm cases with " << jobs << " workers ("
              << angle_format << ").\n" << std::flush;
    {
        std::vector<std::jthread> workers;
        for (unsigned worker = 0; worker < jobs; ++worker)
            workers.emplace_back([&] {
                while (!failed) {
                    const auto index = next.fetch_add(1);
                    if (index >= order.size())
                        return;
                    const auto row = order[index];
                    try {
                        rows[row] = measure(cases[row]);
                        std::lock_guard guard(lock);
                        std::cout << '[' << ++finished << '/' << cases.size() << "] "
                                  << cases[row].name() << ": EPR " << rows[row].epr << std::endl;
                    } catch (...) {
                        std::lock_guard guard(lock);
                        if (!failure) {
                            failure = std::current_exception();
                        }
                        failed = true;
                        return;
                    }
                }
            });
    }
    if (failure)
        std::rethrow_exception(failure);
    publish(output, cases, rows);
    std::cout << "\nQuComm EPR pairs\n" << std::left << std::setw(12) << "Benchmark"
              << std::right << std::setw(8) << "Qubits";
    for (Id port : ports)
        std::cout << std::setw(12) << ("ports=" + std::to_string(port));
    std::cout << '\n';
    for (size_t i = 0; i < cases.size(); i += ports.size()) {
        std::cout << std::left << std::setw(12) << cases[i].family << std::right << std::setw(8)
                  << cases[i].qubits;
        for (size_t p = 0; p < ports.size(); ++p)
            std::cout << std::setw(12) << rows[i + p].epr;
        std::cout << '\n';
    }
    std::cout << "\nResults: " << fs::absolute(output / "results.csv").string() << '\n';
    return 0;
}
