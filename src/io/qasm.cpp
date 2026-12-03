#include "dqc/io/io.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <istream>
#include <numbers>
#include <stdexcept>
#include <unordered_map>

namespace dqc {
namespace {
class Parser {
    std::string text;
    size_t pos = 0, start = 0;
    std::string_view tok;
    using Reg = std::pair<Id, Id>;
    std::unordered_map<std::string, Reg> qregs, cregs;
    Circuit c;
    void next() {
        while (pos < text.size()) {
            if (std::isspace(static_cast<unsigned char>(text[pos]))) {
                ++pos;
                continue;
            }
            if (text.compare(pos, 2, "//") == 0) {
                pos = text.find('\n', pos);
                if (pos == std::string::npos)
                    pos = text.size();
                continue;
            }
            break;
        }
        start = pos;
        if (pos == text.size()) {
            tok = {};
            return;
        }
        char ch = text[pos++];
        if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') {
            while (pos < text.size() &&
                   (std::isalnum(static_cast<unsigned char>(text[pos])) || text[pos] == '_'))
                ++pos;
        } else if (std::isdigit(static_cast<unsigned char>(ch)) || ch == '.') {
            while (pos < text.size() &&
                   (std::isdigit(static_cast<unsigned char>(text[pos])) || text[pos] == '.'))
                ++pos;
            if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
                ++pos;
                if (pos < text.size() && (text[pos] == '+' || text[pos] == '-'))
                    ++pos;
                while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos])))
                    ++pos;
            }
        } else if (ch == '"') {
            pos = text.find('"', pos);
            ++pos;
        } else if (ch == '-' && pos < text.size() && text[pos] == '>')
            ++pos;
        tok = std::string_view(text).substr(start, pos - start);
    }
    std::string take() {
        std::string s(tok);
        next();
        return s;
    }
    bool eat(std::string_view s) {
        if (tok != s)
            return false;
        next();
        return true;
    }
    void expect(std::string_view s) {
        eat(s);
    }
    Id integer() {
        if (tok.empty())
            throw std::invalid_argument("expected QASM integer");
        Id v = 0;
        const auto* end = tok.data() + tok.size();
        const auto [ptr, error] = std::from_chars(tok.data(), end, v);
        if (error != std::errc{} || ptr != end)
            throw std::invalid_argument("invalid QASM integer: " + std::string(tok));
        next();
        return v;
    }
    Angle atom() {
        if (eat("-"))
            return -atom();
        if (eat("+"))
            return atom();
        if (eat("pi"))
            return angle_pi();
        if (eat("(")) {
            Angle v = expr();
            expect(")");
            return v;
        }
        Angle v;
        v = parse_angle(tok);
        next();
        return v;
    }
    Angle term() {
        Angle v = atom();
        while (tok == "*" || tok == "/") {
            bool mul = eat("*");
            if (!mul)
                expect("/");
            Angle r = atom();
            v = mul ? v * r : v / r;
        }
        return v;
    }
    Angle expr() {
        Angle v = term();
        while (tok == "+" || tok == "-") {
            bool plus = eat("+");
            if (!plus)
                expect("-");
            Angle r = term();
            v += plus ? r : -r;
        }
        return v;
    }
    Reg reg(const auto& regs) {
        auto it = regs.find(std::string(tok));
        next();
        auto [base, width] = it->second;
        if (!eat("["))
            return {base, width};
        Id idx = integer();
        expect("]");
        return {base + idx, 1};
    }
    void gate(const std::string& label, const std::vector<Angle>& p, const std::vector<Id>& w) {
        if (label == "swap" || label == "rzz" || label == "cy") {
            Id a = w[0], b = w[1];
            if (label == "cy")
                c.add(Op::Sdg, {b});
            c.add(Op::CX, {a, b});
            if (label == "swap") {
                c.add(Op::CX, {b, a});
                c.add(Op::CX, {a, b});
            }
            if (label == "rzz") {
                c.add(Op::Rz, {b}, p[0]);
                c.add(Op::CX, {a, b});
            }
            if (label == "cy")
                c.add(Op::S, {b});
            return;
        }
        if (label == "u" || label == "U" || label == "u3" || label == "u2") {
            bool u2 = label == "u2";
            Id a = w[0];
            c.add(Op::Rz, {a}, p.back());
            c.add(Op::Ry, {a}, u2 ? angle_pi() / 2 : p[0]);
            c.add(Op::Rz, {a}, p[u2 ? 0 : 1]);
            return;
        }
        if (label == "id") {
            return;
        }
        std::string_view lookup = label;
        if (label == "ccx") {
            lookup = "mcx";
        }
        if (label == "u1" || label == "p")
            lookup = "rz";
        if (label == "cu1")
            lookup = "cp";
        if (label == "CX")
            lookup = "cx";
        for (unsigned i = 0; i < unsigned(Op::Barrier); ++i) {
            Op op = Op(i);
            if (lookup != name(op))
                continue;
            bool param = op == Op::Rx || op == Op::Ry || op == Op::Rz || op == Op::CRz || op == Op::CP;
            c.add(op, w, param ? p[0] : 0);
            return;
        }
    }

  public:
    explicit Parser(std::istream& in) : text(std::istreambuf_iterator<char>(in), {}) {
        next();
    }
    Circuit read() {
        while (!tok.empty()) {
            std::string label = take();
            if (label == "OPENQASM") {
                expect("2.0");
                expect(";");
                continue;
            }
            if (label == "include") {
                expect("\"qelib1.inc\"");
                expect(";");
                continue;
            }
            if (label == "qreg" || label == "creg") {
                std::string id = take();
                expect("[");
                Id width = integer();
                expect("]");
                expect(";");
                Id& n = label == "qreg" ? c.qubits : c.classical_bits;
                (label == "qreg" ? qregs : cregs)[id] = {n, width};
                n += width;
                continue;
            }
            if (label == "measure") {
                auto [q, w] = reg(qregs);
                expect("->");
                auto [bit, bw] = reg(cregs);
                expect(";");
                for (Id j = 0; j < w; ++j)
                    c.readout.emplace_back(q + j, bit + j);
                continue;
            }
            std::vector<Angle> p;
            if (eat("(")) {
                do {
                    p.push_back(expr());
                } while (eat(","));
                expect(")");
            }
            std::vector<Reg> regs;
            do {
                regs.push_back(reg(qregs));
            } while (eat(","));
            expect(";");
            std::vector<Id> wires;
            Id width = 1;
            if (label == "barrier") {
                for (auto [q, n] : regs)
                    for (Id j = 0; j < n; ++j)
                        wires.push_back(q + j);
                c.add(Op::Barrier, wires);
                continue;
            }
            for (auto [q, n] : regs)
                if (n > 1) {
                    width = n;
                }
            for (Id j = 0; j < width; ++j) {
                wires.clear();
                for (auto [q, n] : regs)
                    wires.push_back(q + (n == 1 ? 0 : j));
                gate(label, p, wires);
            }
        }
        return std::move(c);
    }
};
} // namespace
Circuit read_qasm(std::istream& in) {
    return Parser(in).read();
}
} // namespace dqc
