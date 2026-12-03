#include "benchmarks.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <random>

namespace dqc {
namespace {
const Angle pi = angle_pi();
void qft(Circuit& c, bool reference) {
    for (Id i = 0; i < c.qubits; ++i) {
        if (!reference || i + 1 < c.qubits)
            c.add(Op::H, {i});
        for (Id j = i + 1; j < c.qubits; ++j) {
            Angle theta = angle_ldexp(pi, -int(j - i));
            if (reference)
                theta /= 2;
            else
                c.add(Op::Rz, {j}, theta / 2);
            c.add(Op::CX, {j, i});
            c.add(Op::Rz, {i}, -theta / 2);
            c.add(Op::CX, {j, i});
            c.add(Op::Rz, {i}, theta / 2);
        }
    }
}
void qft_fanout(Circuit& c) {
    for (Id i = 0; i < c.qubits; ++i) {
        c.add(Op::H, {i});
        Angle control_phase = 0;
        for (Id j = i + 1; j < c.qubits; ++j) {
            Angle half = angle_ldexp(pi / 2, -int(j - i));
            c.add(Op::Rz, {j}, half);
            control_phase += half;
        }
        if (i + 1 == c.qubits)
            break;
        c.add(Op::Rz, {i}, control_phase);
        for (Id j = i + 1; j < c.qubits; ++j)
            c.add(Op::CX, {i, j});
        for (Id j = i + 1; j < c.qubits; ++j)
            c.add(Op::Rz, {j}, -angle_ldexp(pi / 2, -int(j - i)));
        for (Id j = c.qubits - 1; j > i; --j)
            c.add(Op::CX, {i, j});
    }
}
void rca(Circuit& c) {
    Id start = 0;
    for (; start < c.qubits - 3; start += 2) {
        Id a = start, b = a + 1, t = a + 2;
        c.add(Op::CX, {t, b});
        c.add(Op::CX, {t, a});
        toffoli(c, a, b, t);
    }
    start -= 2;
    c.add(Op::CX, {start, start + 1});
    while (start > 0) {
        start -= 2;
        Id a = start, b = a + 1, t = a + 2;
        toffoli(c, a, b, t);
        c.add(Op::CX, {t, a});
        c.add(Op::CX, {a, b});
    }
}
void mctr(Circuit& c) {
    for (Id half : {0u, 1u, 0u, 1u}) {
        std::vector<Id> controls, idle;
        Id lo = half ? c.qubits / 2 - 1 : 0, hi = half ? c.qubits - 1 : c.qubits / 2 - 1,
           t = c.qubits - 2 + half;
        for (Id i = 0; i < c.qubits; ++i) {
            if (i >= lo && i < hi)
                controls.push_back(i);
            else if (i != t)
                idle.push_back(i);
        }
        // Use the same high-to-low borrowed-wire ordering as the public example.
        std::reverse(idle.begin(), idle.end());
        std::reverse(idle.begin(), idle.begin() + controls.size() - 2);
        dirty_mcx(c, controls, t, idle);
    }
}
// A clean-ancilla AND ladder for the large XOR oracle (RevLib-style reconstruction).
void oracle(Circuit& c, bool raw) {
    Id k = raw ? c.qubits - 1 : c.qubits / 2;
    std::vector<Id> control(k);
    std::iota(control.begin(), control.end(), 0);
    Id t = c.qubits - 1;
    if (raw) {
        control.push_back(t);
        c.add(Op::MCX, control);
        return;
    }
    for (Id j = 1; j < k - 1; ++j)
        toffoli(c, j == 1 ? 0 : k + j - 2, j, k + j - 1);
    toffoli(c, k == 2 ? 0 : k + k - 3, k - 1, t);
    for (Id j = k - 2; j > 0; --j)
        toffoli(c, j == 1 ? 0 : k + j - 2, j, k + j - 1);
}
void uccsd(Circuit& c) {
    // Spin-conserving occupied-to-virtual singles/doubles from an active-space reference.
    // Each excitation is expanded as Jordan-Wigner Pauli rotations, first-order Trotter.
    Id n = c.qubits;
    Id electrons = n == 8 ? 4 : n == 12 ? 6 : 10; // neutral LiH, BeH2, CH4
    std::vector<Id> occupied, virtuals;
    auto spin = [n](Id q) { return q / (n / 2); };
    for (Id q = 0; q < n; ++q) {
        if (q % (n / 2) < electrons / 2) {
            occupied.push_back(q);
            c.add(Op::X, {q});
        } else
            virtuals.push_back(q);
    }
    auto excitation = [&](std::vector<Id> sites, Id creators) {
        // Multiply individual JW strings (X - iY)/2 for creation, (X + iY)/2 for annihilation.
        for (unsigned mask = 0; mask < (1u << sites.size()); ++mask) {
            std::vector<unsigned> word(n);
            int phase = 0;
            for (unsigned j = 0; j < sites.size(); ++j) {
                bool y = (mask >> j) & 1;
                if (y)
                    phase += j < creators ? 3 : 1;
                for (Id q = 0; q <= sites[j]; ++q) {
                    unsigned right = q < sites[j] ? 3u : (y ? 2u : 1u), left = word[q]; // I,X,Y,Z
                    if (!left || left == right)
                        word[q] = left ^ right;
                    else {
                        phase += (left % 3 + 1 == right) ? 1 : 3;
                        word[q] = 6 - left - right;
                    }
                }
            }
            if (!(phase & 1))
                continue;
            std::vector<Id> support;
            for (Id q = 0; q < n; ++q)
                if (word[q]) {
                    support.push_back(q);
                    if (word[q] == 2)
                        c.add(Op::Sdg, {q});
                    if (word[q] != 3)
                        c.add(Op::H, {q});
                }
            for (size_t j = 1; j < support.size(); ++j)
                c.add(Op::CX, {support[j - 1], support[j]});
            c.add(Op::Rz, {support.back()}, (phase % 4 == 1 ? 1 : -1) * 0.4 / (1u << sites.size()));
            for (size_t j = support.size() - 1; j > 0; --j)
                c.add(Op::CX, {support[j - 1], support[j]});
            for (Id q : support) {
                if (word[q] != 3)
                    c.add(Op::H, {q});
                if (word[q] == 2)
                    c.add(Op::S, {q});
            }
        }
    };
    for (Id i : occupied)
        for (Id a : virtuals)
            if (spin(i) == spin(a))
                excitation({a, i}, 1);
    for (size_t i = 0; i < occupied.size(); ++i)
        for (size_t j = i + 1; j < occupied.size(); ++j)
            for (size_t a = 0; a < virtuals.size(); ++a)
                for (size_t b = a + 1; b < virtuals.size(); ++b)
                    if (spin(occupied[i]) + spin(occupied[j]) == spin(virtuals[a]) + spin(virtuals[b]))
                        excitation({virtuals[a], virtuals[b], occupied[j], occupied[i]}, 2);
}
} // namespace
Circuit benchmark(std::string_view f, Id n, std::uint64_t seed) {
    Circuit c(n);
    std::mt19937_64 rng(seed);
    if (f == "qft-fanout")
        qft_fanout(c);
    else if (f == "qft" || f == "qft-ref")
        qft(c, f == "qft-ref");
    else if (f == "rca")
        rca(c);
    else if (f == "bv" || f == "bv-fanout") {
        if (f == "bv") {
            c.add(Op::X, {0});
            for (Id q = 0; q < n; ++q)
                c.add(Op::H, {q});
        }
        for (Id q = 1; q < n; ++q)
            if (f == "bv-fanout" || rng() % 3 != 0) {
                if (f == "bv")
                    c.add(Op::CX, {q, 0});
                else
                    c.add(Op::CX, {0, q});
            }
        if (f == "bv")
            for (Id q = 1; q < n; ++q)
                c.add(Op::H, {q});
    } else if (f == "mctr") {
        mctr(c);
    } else if (f == "qaoa") {
        // Sample exactly floor(n*n/5) edges without replacement, a MaxCut cost layer.
        std::vector<std::pair<Id, Id>> edges;
        for (Id a = 0; a < n; ++a)
            for (Id b = a + 1; b < n; ++b)
                edges.emplace_back(a, b);
        std::shuffle(edges.begin(), edges.end(), rng);
        for (size_t i = 0; i < size_t(n) * n / 5; ++i) {
            auto [a, b] = edges[i];
            c.add(Op::CX, {a, b});
            c.add(Op::Rz, {b}, 0.1);
            c.add(Op::CX, {a, b});
        }
    } else if (f == "uccsd")
        uccsd(c);
    else if (f == "xor" || f == "xorr")
        oracle(c, f == "xorr");
    else if (f == "grover") {
        // One all-ones Grover iterate. The AND target is prepared in |-> by the caller.
        oracle(c, false);
        for (Id i = 0; i < n / 2; ++i) {
            c.add(Op::H, {i});
            c.add(Op::X, {i});
        }
        oracle(c, false);
        for (Id i = 0; i < n / 2; ++i) {
            c.add(Op::X, {i});
            c.add(Op::H, {i});
        }
    }
    return c;
}
} // namespace dqc
