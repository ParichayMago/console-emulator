#include "assembler.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <sstream>

#include "cartridge.h"
#include "isa.h"
#include "png_tiles.h"

namespace cobble {
namespace {

constexpr int64_t kRomEnd = 0xA000;
constexpr int64_t kRamStart = 0xA000;
constexpr int64_t kRamEnd = 0xC000;
constexpr int kMaxIncludeDepth = 16;
constexpr size_t kMaxErrors = 100;

std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string dirOf(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? "." : path.substr(0, slash == 0 ? 1 : slash);
}

std::string stem(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    const size_t dot = name.find_last_of('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

std::string joinPath(const std::string& dir, const std::string& rel) {
    if (!rel.empty() && rel[0] == '/') return rel;
    return dir + "/" + rel;
}

bool readFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return true;
}

std::string hex(int64_t v, int digits) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "$%0*llX", digits, static_cast<unsigned long long>(v));
    return buf;
}

// ---------------------------------------------------------------------------------------------
// Tokens

enum class Tok { Ident, Number, String, Punct, End };

struct Token {
    Tok kind = Tok::End;
    std::string text;  // identifier, punctuation or string contents
    int64_t value = 0;
};

struct AsmError {
    std::string message;
};

bool isIdentStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '@';
}
bool isIdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; }

char escapeChar(char c) {
    switch (c) {
        case 'n': return '\n';
        case 't': return '\t';
        case 'r': return '\r';
        case '0': return '\0';
        default: return c;  // \\ \" \'
    }
}

bool isPunct(const Token& t, const char* p) { return t.kind == Tok::Punct && t.text == p; }

// True when the previous token ends a value, so a following '%' is the remainder operator
// rather than the start of a binary number.
bool afterValue(const std::vector<Token>& toks) {
    if (toks.empty()) return false;
    const Token& t = toks.back();
    if (t.kind == Tok::Ident) {
        // Directives and the mnemonic at the start of a statement are not values.
        const bool statementStart = toks.size() == 1 || isPunct(toks[toks.size() - 2], ":");
        return t.text[0] != '.' && !statementStart;
    }
    return t.kind == Tok::Number || isPunct(t, ")");
}

std::vector<Token> tokenize(const std::string& line) {
    std::vector<Token> toks;
    size_t i = 0;
    const size_t n = line.size();
    while (i < n) {
        const char c = line[i];
        if (c == ';') break;
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        Token t;
        if (c == '$' && i + 1 < n && std::isxdigit(static_cast<unsigned char>(line[i + 1]))) {
            size_t j = i + 1;
            while (j < n && (std::isxdigit(static_cast<unsigned char>(line[j])) || line[j] == '_')) ++j;
            t.kind = Tok::Number;
            std::string digits = line.substr(i + 1, j - i - 1);
            digits.erase(std::remove(digits.begin(), digits.end(), '_'), digits.end());
            if (digits.size() > 8) throw AsmError{"number too large: " + line.substr(i, j - i)};
            t.value = int64_t(std::stoull(digits, nullptr, 16));
            i = j;
        } else if (c == '%' && i + 1 < n && (line[i + 1] == '0' || line[i + 1] == '1') && !afterValue(toks)) {
            size_t j = i + 1;
            int64_t v = 0;
            int bits = 0;
            while (j < n && (line[j] == '0' || line[j] == '1' || line[j] == '_')) {
                if (line[j] != '_') {
                    v = v * 2 + (line[j] - '0');
                    ++bits;
                }
                ++j;
            }
            if (bits > 32) throw AsmError{"binary number too long"};
            t.kind = Tok::Number;
            t.value = v;
            i = j;
        } else if (std::isdigit(static_cast<unsigned char>(c))) {
            size_t j = i;
            while (j < n && (std::isalnum(static_cast<unsigned char>(line[j])) || line[j] == '_')) ++j;
            std::string text = line.substr(i, j - i);
            text.erase(std::remove(text.begin(), text.end(), '_'), text.end());
            t.kind = Tok::Number;
            try {
                size_t used = 0;
                const bool isHex = text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
                t.value = int64_t(std::stoull(isHex ? text.substr(2) : text, &used, isHex ? 16 : 10));
                if (used != (isHex ? text.size() - 2 : text.size())) throw AsmError{"bad number: " + text};
            } catch (const std::logic_error&) {
                throw AsmError{"bad number: " + text};
            }
            i = j;
        } else if (isIdentStart(c)) {
            size_t j = i + 1;
            while (j < n && isIdentChar(line[j])) ++j;
            t.kind = Tok::Ident;
            t.text = line.substr(i, j - i);
            i = j;
        } else if (c == '"') {
            size_t j = i + 1;
            std::string s;
            while (j < n && line[j] != '"') {
                if (line[j] == '\\' && j + 1 < n) {
                    s += escapeChar(line[j + 1]);
                    j += 2;
                } else {
                    s += line[j++];
                }
            }
            if (j >= n) throw AsmError{"unterminated string"};
            t.kind = Tok::String;
            t.text = s;
            i = j + 1;
        } else if (c == '\'') {
            size_t j = i + 1;
            char ch;
            if (j < n && line[j] == '\\' && j + 1 < n) {
                ch = escapeChar(line[j + 1]);
                j += 2;
            } else if (j < n) {
                ch = line[j++];
            } else {
                throw AsmError{"unterminated character constant"};
            }
            if (j >= n || line[j] != '\'') throw AsmError{"unterminated character constant"};
            t.kind = Tok::Number;
            t.value = static_cast<unsigned char>(ch);
            i = j + 1;
        } else {
            t.kind = Tok::Punct;
            if ((c == '<' || c == '>') && i + 1 < n && line[i + 1] == c) {
                t.text = std::string(2, c);
                i += 2;
            } else if (std::string(",:#[]()+-*/%&|^~=").find(c) != std::string::npos) {
                t.text = std::string(1, c);
                ++i;
            } else {
                throw AsmError{std::string("unexpected character '") + c + "'"};
            }
        }
        toks.push_back(t);
    }
    return toks;
}


int regNumber(const Token& t, char prefix, int count) {
    if (t.kind != Tok::Ident || t.text.size() != 2) return -1;
    if (std::tolower(static_cast<unsigned char>(t.text[0])) != prefix) return -1;
    const int n = t.text[1] - '0';
    return (n >= 0 && n < count) ? n : -1;
}

bool isSp(const Token& t) { return t.kind == Tok::Ident && upper(t.text) == "SP"; }

bool isReservedName(const std::string& name) {
    Token t{Tok::Ident, name, 0};
    return regNumber(t, 'r', 8) >= 0 || regNumber(t, 'w', 4) >= 0 || isSp(t);
}

// ---------------------------------------------------------------------------------------------
// Operands

enum class Opk { Reg, Pair, Sp, Imm, Mem, Ptr, Expr };

using Tokens = std::vector<Token>;

struct Operand {
    Opk kind = Opk::Expr;
    int num = 0;    // register or pair number
    int mode = 0;   // pointer mode
    Tokens expr;    // immediate, address, or pointer offset
};

std::vector<Tokens> splitCommas(const Tokens& toks, size_t from) {
    std::vector<Tokens> parts;
    if (from >= toks.size()) return parts;
    Tokens cur;
    int depth = 0;
    for (size_t i = from; i < toks.size(); ++i) {
        const Token& t = toks[i];
        if (isPunct(t, "(") || isPunct(t, "[")) ++depth;
        if (isPunct(t, ")") || isPunct(t, "]")) --depth;
        if (depth == 0 && isPunct(t, ",")) {
            if (cur.empty()) throw AsmError{"empty operand"};
            parts.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(t);
        }
    }
    if (cur.empty()) throw AsmError{"empty operand"};
    parts.push_back(cur);
    return parts;
}

Operand parseOperand(const Tokens& t) {
    Operand op;
    if (t.size() == 1 && regNumber(t[0], 'r', 8) >= 0) {
        op.kind = Opk::Reg;
        op.num = regNumber(t[0], 'r', 8);
        return op;
    }
    if (t.size() == 1 && regNumber(t[0], 'w', 4) >= 0) {
        op.kind = Opk::Pair;
        op.num = regNumber(t[0], 'w', 4);
        return op;
    }
    if (t.size() == 1 && isSp(t[0])) {
        op.kind = Opk::Sp;
        return op;
    }
    if (isPunct(t[0], "#")) {
        if (t.size() < 2) throw AsmError{"missing value after #"};
        op.kind = Opk::Imm;
        op.expr.assign(t.begin() + 1, t.end());
        return op;
    }
    if (isPunct(t[0], "[")) {
        if (!isPunct(t.back(), "]") || t.size() < 3) throw AsmError{"missing ] in memory operand"};
        Tokens inner(t.begin() + 1, t.end() - 1);
        const int p = regNumber(inner[0], 'w', 4);
        if (p < 0) {
            if (regNumber(inner[0], 'r', 8) >= 0) throw AsmError{"pointers must be pairs w0-w3, not " + inner[0].text};
            op.kind = Opk::Mem;
            op.expr = inner;
            return op;
        }
        op.kind = Opk::Ptr;
        op.num = p;
        if (inner.size() == 1) {
            op.mode = kPtrPlain;
        } else if (inner.size() == 2 && isPunct(inner[1], "+")) {
            op.mode = kPtrPostInc;
        } else if (inner.size() == 2 && isPunct(inner[1], "-")) {
            op.mode = kPtrPostDec;
        } else if (isPunct(inner[1], "+")) {
            op.mode = kPtrOffset;
            op.expr.assign(inner.begin() + 2, inner.end());
        } else {
            throw AsmError{"pointer operand must be [wP], [wP+], [wP-] or [wP+offset]"};
        }
        return op;
    }
    op.kind = Opk::Expr;
    op.expr = t;
    return op;
}

std::vector<Opk> signature(Enc enc) {
    switch (enc) {
        case Enc::Implied: return {};
        case Enc::Abs16: return {Opk::Expr};
        case Enc::Rel8: return {Opk::Expr};
        case Enc::PairByte: return {Opk::Pair};
        case Enc::Regs: return {Opk::Reg, Opk::Reg};
        case Enc::RegsImm8: return {Opk::Reg, Opk::Imm};
        case Enc::PtrLoad: return {Opk::Reg, Opk::Ptr};
        case Enc::PtrStore: return {Opk::Ptr, Opk::Reg};
        case Enc::PairReg: return {Opk::Pair, Opk::Reg};
        case Enc::PairImm16: return {Opk::Pair, Opk::Imm};
        case Enc::PairPair: return {Opk::Pair, Opk::Pair};
        case Enc::SpPair: return {Opk::Sp, Opk::Pair};
        case Enc::PairSp: return {Opk::Pair, Opk::Sp};
        case Enc::SpImm16: return {Opk::Sp, Opk::Imm};
        case Enc::OpRegImm8: return {Opk::Reg, Opk::Imm};
        case Enc::OpPairImm16: return {Opk::Pair, Opk::Imm};
        case Enc::OpPair: return {Opk::Pair};
        case Enc::OpRegAbs: return {Opk::Reg, Opk::Mem};
        case Enc::OpAbsReg: return {Opk::Mem, Opk::Reg};
        case Enc::OpReg: return {Opk::Reg};
    }
    return {};
}

const char* formText(Enc enc) {
    switch (enc) {
        case Enc::Implied: return "";
        case Enc::Abs16: return "address";
        case Enc::Rel8: return "target";
        case Enc::PairByte: return "wP";
        case Enc::Regs: return "rd, rs";
        case Enc::RegsImm8: return "rd, #imm8";
        case Enc::PtrLoad: return "r, [wP] / [wP+] / [wP-] / [wP+off]";
        case Enc::PtrStore: return "[wP] / [wP+] / [wP-] / [wP+off], r";
        case Enc::PairReg: return "wP, rs";
        case Enc::PairImm16: return "wP, #imm16";
        case Enc::PairPair: return "wD, wS";
        case Enc::SpPair: return "SP, wP";
        case Enc::PairSp: return "wP, SP";
        case Enc::SpImm16: return "SP, #imm16";
        case Enc::OpRegImm8: return "r, #imm8";
        case Enc::OpPairImm16: return "wP, #imm16";
        case Enc::OpPair: return "wP";
        case Enc::OpRegAbs: return "r, [address]";
        case Enc::OpAbsReg: return "[address], r";
        case Enc::OpReg: return "r";
    }
    return "";
}

std::string canonicalMnemonic(const std::string& m) {
    const std::string u = upper(m);
    if (u == "BEQ") return "BZ";
    if (u == "BNE") return "BNZ";
    if (u == "BLO") return "BC";
    if (u == "BHS") return "BNC";
    return u;
}

// ---------------------------------------------------------------------------------------------
// Assembler

struct Value {
    int64_t v = 0;
    bool known = true;
};

struct SourceFile {
    std::string name;
    std::string dir;
    std::vector<std::string> lines;
};

class Assembler {
public:
    AsmResult run(const std::string& source, const std::string& name, const std::string& dir, bool rootIsFile) {
        root_ = std::make_shared<SourceFile>();
        root_->name = name;
        root_->dir = dir;
        splitLines(source, root_->lines);
        if (rootIsFile) noteDependency(name);

        // Layout passes until every symbol keeps its value, then one final pass that emits and reports.
        for (int pass = 0; pass < 8; ++pass) {
            changed_ = false;
            runPass(false);
            if (!changed_ && pass > 0) break;
        }
        runPass(true);

        AsmResult res;
        res.errors = errors_;
        res.diagnostics = diagnostics_;
        res.dependencies = dependencies_;
        res.ok = errors_.empty();
        res.rom = rom_;
        res.title = title_;
        res.symbols = symbols_;
        res.labels = labels_;
        res.ramBlocks = ramBlocks_;
        return res;
    }

private:
    static void splitLines(const std::string& text, std::vector<std::string>& out) {
        std::string line;
        std::istringstream in(text);
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            out.push_back(line);
        }
    }

    void runPass(bool final) {
        final_ = final;
        romPc_ = 0;
        ramPc_ = kRamStart;
        ramBlocks_.clear();
        inRam_ = false;
        scope_.clear();
        definedThisPass_.clear();
        rom_.clear();
        written_.clear();
        title_.clear();
        processFile(*root_, 0);
    }

    void processFile(const SourceFile& file, int depth) {
        for (size_t i = 0; i < file.lines.size(); ++i) {
            curFile_ = file.name;
            curLine_ = int(i + 1);
            try {
                processLine(file, file.lines[i], depth);
            } catch (const AsmError& e) {
                report(e.message);
            }
        }
    }

    void report(const std::string& msg) {
        if (!final_ || errors_.size() >= kMaxErrors) return;
        errors_.push_back(curFile_ + ":" + std::to_string(curLine_) + ": " + msg);
        diagnostics_.push_back({curFile_, curLine_, msg});
    }

    void noteDependency(const std::string& path) {
        if (dependencySet_.insert(path).second) dependencies_.push_back(path);
    }

    int64_t& pc() { return inRam_ ? ramPc_ : romPc_; }

    std::string qualify(const std::string& name) const {
        if (name[0] == '@') {
            if (scope_.empty()) throw AsmError{"local label " + name + " has no enclosing label"};
            return scope_ + name;
        }
        return name;
    }

    void define(const std::string& rawName, int64_t value, bool isLabel) {
        if (isReservedName(rawName)) throw AsmError{"'" + rawName + "' is a register name"};
        if (rawName[0] == '.') throw AsmError{"symbol names cannot start with '.'"};
        if (isLabel && rawName[0] != '@') scope_ = rawName;
        const std::string name = qualify(rawName);
        if (!definedThisPass_.insert(name).second) throw AsmError{"'" + name + "' is already defined"};
        auto it = symbols_.find(name);
        if (it == symbols_.end() || it->second != value) changed_ = true;
        symbols_[name] = value;
        if (isLabel) labels_.insert(name);
    }

    // --- expressions ---

    struct ExprParser {
        Assembler& a;
        const Tokens& t;
        size_t i = 0;

        const Token* peek() const { return i < t.size() ? &t[i] : nullptr; }
        bool accept(const char* p) {
            if (i < t.size() && isPunct(t[i], p)) {
                ++i;
                return true;
            }
            return false;
        }
        static Value combine(Value x, Value y, int64_t v) { return {v, x.known && y.known}; }

        Value parseOr() {
            Value x = parseXor();
            while (accept("|")) { Value y = parseXor(); x = combine(x, y, x.v | y.v); }
            return x;
        }
        Value parseXor() {
            Value x = parseAnd();
            while (accept("^")) { Value y = parseAnd(); x = combine(x, y, x.v ^ y.v); }
            return x;
        }
        Value parseAnd() {
            Value x = parseShift();
            while (accept("&")) { Value y = parseShift(); x = combine(x, y, x.v & y.v); }
            return x;
        }
        Value parseShift() {
            Value x = parseAdd();
            for (;;) {
                if (accept("<<")) { Value y = parseAdd(); x = combine(x, y, (y.v >= 0 && y.v < 63) ? x.v << y.v : 0); }
                else if (accept(">>")) { Value y = parseAdd(); x = combine(x, y, (y.v >= 0 && y.v < 63) ? x.v >> y.v : 0); }
                else return x;
            }
        }
        Value parseAdd() {
            Value x = parseMul();
            for (;;) {
                if (accept("+")) { Value y = parseMul(); x = combine(x, y, x.v + y.v); }
                else if (accept("-")) { Value y = parseMul(); x = combine(x, y, x.v - y.v); }
                else return x;
            }
        }
        Value parseMul() {
            Value x = parseUnary();
            for (;;) {
                if (accept("*")) { Value y = parseUnary(); x = combine(x, y, x.v * y.v); }
                else if (accept("/")) {
                    Value y = parseUnary();
                    if (y.known && y.v == 0) throw AsmError{"division by zero"};
                    x = combine(x, y, y.v ? x.v / y.v : 0);
                } else if (accept("%")) {
                    Value y = parseUnary();
                    if (y.known && y.v == 0) throw AsmError{"division by zero"};
                    x = combine(x, y, y.v ? x.v % y.v : 0);
                } else return x;
            }
        }
        Value parseUnary() {
            if (accept("-")) { Value x = parseUnary(); return {-x.v, x.known}; }
            if (accept("+")) return parseUnary();
            if (accept("~")) { Value x = parseUnary(); return {~x.v, x.known}; }
            return parsePrimary();
        }
        Value parsePrimary() {
            const Token* tok = peek();
            if (!tok) throw AsmError{"expression expected"};
            if (tok->kind == Tok::Number) { ++i; return {tok->value, true}; }
            if (accept("(")) {
                Value x = parseOr();
                if (!accept(")")) throw AsmError{"missing )"};
                return x;
            }
            if (tok->kind == Tok::Ident) {
                ++i;
                const std::string fn = lower(tok->text);
                if ((fn == "lo" || fn == "hi") && accept("(")) {
                    Value x = parseOr();
                    if (!accept(")")) throw AsmError{"missing ) after " + fn + "("};
                    return {fn == "lo" ? (x.v & 0xFF) : ((x.v >> 8) & 0xFF), x.known};
                }
                if (isReservedName(tok->text)) throw AsmError{"register " + tok->text + " cannot be used in an expression"};
                return a.lookup(tok->text);
            }
            throw AsmError{"unexpected '" + tok->text + "' in expression"};
        }
    };

    Value lookup(const std::string& raw) {
        const std::string name = qualify(raw);
        auto it = symbols_.find(name);
        if (it != symbols_.end()) return {it->second, true};
        if (final_) throw AsmError{"undefined symbol '" + name + "'"};
        return {0, false};
    }

    Value eval(const Tokens& t) {
        if (t.empty()) throw AsmError{"expression expected"};
        ExprParser p{*this, t};
        Value v = p.parseOr();
        if (p.i != t.size()) throw AsmError{"unexpected '" + t[p.i].text + "' after expression"};
        return v;
    }

    int64_t evalKnown(const Tokens& t, const char* what) {
        Value v = eval(t);
        if (!v.known) throw AsmError{std::string(what) + " uses a symbol that is not defined yet"};
        return v.v;
    }

    // --- output ---

    void emit(int64_t byte) {
        if (inRam_) throw AsmError{"cannot place data in the .ram section (use .ds to reserve space)"};
        if (romPc_ >= kRomEnd) throw AsmError{"ROM is full: data past $9FFF"};
        if (final_) {
            const size_t a = size_t(romPc_);
            if (rom_.size() <= a) {
                rom_.resize(a + 1, 0xFF);
                written_.resize(a + 1, false);
            }
            if (written_[a]) throw AsmError{"output overlaps earlier output at " + hex(romPc_, 4)};
            rom_[a] = uint8_t(byte);
            written_[a] = true;
        }
        ++romPc_;
    }

    void emit16(int64_t v) {
        emit(v & 0xFF);
        emit((v >> 8) & 0xFF);
    }

    int64_t checkRange(Value v, int64_t lo, int64_t hi, const char* what) {
        if (v.known && (v.v < lo || v.v > hi)) {
            throw AsmError{std::string(what) + " " + std::to_string(v.v) + " is out of range (" +
                           std::to_string(lo) + ".." + std::to_string(hi) + ")"};
        }
        return v.v;
    }

    // --- statements ---

    void processLine(const SourceFile& file, const std::string& line, int depth) {
        Tokens t = tokenize(line);
        if (t.empty()) return;
        size_t i = 0;

        if (t.size() >= 2 && t[0].kind == Tok::Ident && isPunct(t[1], ":")) {
            define(t[0].text, pc(), true);
            i = 2;
            if (i == t.size()) return;
        }
        if (t.size() >= i + 2 && t[i].kind == Tok::Ident && isPunct(t[i + 1], "=")) {
            const Value v = eval(Tokens(t.begin() + long(i) + 2, t.end()));
            if (v.known) define(t[i].text, v.v, false);
            else changed_ = true;
            return;
        }
        if (t[i].kind != Tok::Ident) throw AsmError{"expected an instruction or directive"};
        if (t[i].text[0] == '.') {
            directive(file, lower(t[i].text), t, i + 1, depth);
        } else {
            instruction(t[i].text, t, i + 1);
        }
    }

    std::string stringArg(const Tokens& t, size_t from, const char* dir) {
        if (from + 1 != t.size() || t[from].kind != Tok::String) {
            throw AsmError{std::string(dir) + " expects one string in double quotes"};
        }
        return t[from].text;
    }

    void directive(const SourceFile& file, const std::string& d, const Tokens& t, size_t from, int depth) {
        if (d == ".org") {
            const int64_t a = evalKnown(Tokens(t.begin() + long(from), t.end()), ".org address");
            if (inRam_ ? (a < kRamStart || a > kRamEnd) : (a < 0 || a > kRomEnd)) {
                throw AsmError{".org " + hex(a, 4) + " is outside the " + (inRam_ ? "RAM ($A000-$BFFF)" : "ROM ($0000-$9FFF)")};
            }
            pc() = a;
        } else if (d == ".rom" || d == ".ram") {
            if (from != t.size()) throw AsmError{d + " takes no arguments"};
            inRam_ = d == ".ram";
        } else if (d == ".db" || d == ".byte") {
            for (const Tokens& part : splitCommas(t, from)) {
                if (part.size() == 1 && part[0].kind == Tok::String) {
                    for (char c : part[0].text) emit(static_cast<unsigned char>(c));
                } else {
                    emit(checkRange(eval(part), -128, 255, "byte value") & 0xFF);
                }
            }
        } else if (d == ".dw" || d == ".word") {
            for (const Tokens& part : splitCommas(t, from)) emit16(checkRange(eval(part), -32768, 65535, "word value"));
        } else if (d == ".ds") {
            const auto parts = splitCommas(t, from);
            if (parts.empty() || parts.size() > 2) throw AsmError{".ds expects a count and an optional fill byte"};
            const int64_t count = evalKnown(parts[0], ".ds count");
            if (count < 0 || count > 0x10000) throw AsmError{".ds count out of range"};
            if (inRam_) {
                if (parts.size() == 2) throw AsmError{".ds in .ram cannot have a fill value"};
                if (count > 0) ramBlocks_.emplace(uint16_t(ramPc_), int(count));
                ramPc_ += count;
                if (ramPc_ > kRamEnd) throw AsmError{"RAM is full: reserved space past $BFFF"};
            } else {
                const int64_t fill = parts.size() == 2 ? checkRange(eval(parts[1]), -128, 255, "fill byte") : 0;
                for (int64_t k = 0; k < count; ++k) emit(fill & 0xFF);
            }
        } else if (d == ".align") {
            const int64_t n = evalKnown(Tokens(t.begin() + long(from), t.end()), ".align");
            if (n <= 0 || n > 0x4000) throw AsmError{".align must be between 1 and 16384"};
            while (pc() % n != 0) {
                if (inRam_) ++ramPc_; else emit(0);
            }
        } else if (d == ".pix") {
            for (const Tokens& part : splitCommas(t, from)) {
                if (part.size() != 1 || part[0].kind != Tok::String) throw AsmError{".pix expects strings of pixel digits"};
                const std::string& s = part[0].text;
                if (s.size() % 2 != 0) throw AsmError{".pix needs an even number of pixels"};
                for (size_t k = 0; k < s.size(); k += 2) emit(pixelDigit(s[k]) << 4 | pixelDigit(s[k + 1]));
            }
        } else if (d == ".equ") {
            const auto parts = splitCommas(t, from);
            if (parts.size() != 2 || parts[0].size() != 1 || parts[0][0].kind != Tok::Ident) {
                throw AsmError{".equ expects NAME, value"};
            }
            const Value v = eval(parts[1]);
            if (v.known) define(parts[0][0].text, v.v, false);
            else changed_ = true;
        } else if (d == ".title") {
            title_ = stringArg(t, from, ".title");
            if (title_.size() > kCartTitleSize) throw AsmError{"title is longer than 32 characters"};
        } else if (d == ".include") {
            if (depth >= kMaxIncludeDepth) throw AsmError{"includes nested too deeply"};
            const std::string path = joinPath(file.dir, stringArg(t, from, ".include"));
            const SourceFile& inc = loadInclude(path);
            const std::string savedFile = curFile_;
            const int savedLine = curLine_;
            processFile(inc, depth + 1);
            curFile_ = savedFile;
            curLine_ = savedLine;
        } else if (d == ".incpng") {
            const std::string path = joinPath(file.dir, stringArg(t, from, ".incpng"));
            const PngTiles& png = loadPng(path);
            for (uint8_t b : png.bytes) emit(b);
            if (!png.error.empty()) throw AsmError{path + ": " + png.error};
        } else if (d == ".incbin") {
            const std::string path = joinPath(file.dir, stringArg(t, from, ".incbin"));
            const std::string& data = loadBinary(path);
            for (char c : data) emit(static_cast<unsigned char>(c));
        } else {
            throw AsmError{"unknown directive " + d};
        }
    }

    static int pixelDigit(char c) {
        if (c == '.') return 0;
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        throw AsmError{std::string("'") + c + "' is not a pixel digit (0-9, A-F, or . for 0)"};
    }

    const SourceFile& loadInclude(const std::string& path) {
        noteDependency(path);
        auto it = includes_.find(path);
        if (it != includes_.end()) return *it->second;
        std::string text;
        if (!readFile(path, text)) throw AsmError{"cannot read include file " + path};
        auto f = std::make_shared<SourceFile>();
        f->name = path;
        f->dir = dirOf(path);
        splitLines(text, f->lines);
        includes_[path] = f;
        return *f;
    }

    const PngTiles& loadPng(const std::string& path) {
        noteDependency(path);
        auto it = pngs_.find(path);
        if (it != pngs_.end()) return it->second;
        std::string data;
        PngTiles tiles;
        if (!readFile(path, data)) tiles.error = "cannot read picture file " + path;
        else tiles = tilesFromPng(data);
        return pngs_[path] = std::move(tiles);
    }

    const std::string& loadBinary(const std::string& path) {
        noteDependency(path);
        auto it = binaries_.find(path);
        if (it != binaries_.end()) return it->second;
        std::string data;
        if (!readFile(path, data)) throw AsmError{"cannot read binary file " + path};
        return binaries_[path] = data;
    }

    void instruction(const std::string& mnemonic, const Tokens& t, size_t from) {
        const std::string m = canonicalMnemonic(mnemonic);
        std::vector<Operand> ops;
        for (const Tokens& part : splitCommas(t, from)) ops.push_back(parseOperand(part));

        std::vector<const InstrDef*> candidates;
        for (const InstrDef& d : instructionSet()) {
            if (m == d.mnemonic) candidates.push_back(&d);
        }
        if (candidates.empty()) throw AsmError{"unknown instruction " + mnemonic};
        for (const InstrDef* d : candidates) {
            const auto sig = signature(d->enc);
            if (sig.size() != ops.size()) continue;
            bool match = true;
            for (size_t k = 0; k < sig.size(); ++k) match &= sig[k] == ops[k].kind;
            if (match) {
                encode(*d, ops);
                return;
            }
        }
        std::string forms;
        for (const InstrDef* d : candidates) {
            forms += "\n    " + std::string(d->mnemonic) + (*formText(d->enc) ? " " : "") + formText(d->enc);
        }
        throw AsmError{"invalid operands for " + m + "; accepted forms:" + forms};
    }

    void encode(const InstrDef& d, const std::vector<Operand>& ops) {
        auto imm8 = [&](const Tokens& e) { return checkRange(eval(e), -128, 255, "8-bit value") & 0xFF; };
        auto imm16 = [&](const Tokens& e) { return checkRange(eval(e), -32768, 65535, "16-bit value") & 0xFFFF; };
        auto addr16 = [&](const Tokens& e) { return checkRange(eval(e), 0, 65535, "address"); };
        auto ptrByte = [&](const Operand& p, int r) {
            emit(r << 4 | p.mode << 2 | p.num);
            if (p.mode == kPtrOffset) emit(checkRange(eval(p.expr), 0, 255, "pointer offset"));
        };
        const int64_t start = romPc_;

        switch (d.enc) {
            case Enc::Implied: emit(d.opcode); break;
            case Enc::Abs16: emit(d.opcode); emit16(addr16(ops[0].expr)); break;
            case Enc::Rel8: {
                const Value target = eval(ops[0].expr);
                const int64_t rel = target.v - (start + 2);
                if (target.known && (rel < -128 || rel > 127)) {
                    throw AsmError{"branch target is " + std::to_string(rel) +
                                   " bytes away (limit -128..127); use JMP or an opposite branch around a JMP"};
                }
                emit(d.opcode);
                emit(rel & 0xFF);
                break;
            }
            case Enc::PairByte: emit(d.opcode); emit(ops[0].num); break;
            case Enc::Regs:
            case Enc::PairPair: emit(d.opcode); emit(ops[0].num << 4 | ops[1].num); break;
            case Enc::RegsImm8: emit(d.opcode); emit(ops[0].num << 4); emit(imm8(ops[1].expr)); break;
            case Enc::PtrLoad: emit(d.opcode); ptrByte(ops[1], ops[0].num); break;
            case Enc::PtrStore: emit(d.opcode); ptrByte(ops[0], ops[1].num); break;
            case Enc::PairReg: emit(d.opcode); emit(ops[1].num << 4 | ops[0].num); break;
            case Enc::PairImm16: emit(d.opcode); emit(ops[0].num); emit16(imm16(ops[1].expr)); break;
            case Enc::SpPair: emit(d.opcode); emit(ops[1].num); break;
            case Enc::PairSp: emit(d.opcode); emit(ops[0].num); break;
            case Enc::SpImm16: emit(d.opcode); emit16(imm16(ops[1].expr)); break;
            case Enc::OpRegImm8: emit(d.opcode + ops[0].num); emit(imm8(ops[1].expr)); break;
            case Enc::OpPairImm16: emit(d.opcode + ops[0].num); emit16(imm16(ops[1].expr)); break;
            case Enc::OpPair: emit(d.opcode + ops[0].num); break;
            case Enc::OpRegAbs: emit(d.opcode + ops[0].num); emit16(addr16(ops[1].expr)); break;
            case Enc::OpAbsReg: emit(d.opcode + ops[1].num); emit16(addr16(ops[0].expr)); break;
            case Enc::OpReg: emit(d.opcode + ops[0].num); break;
        }
    }

    std::shared_ptr<SourceFile> root_;
    std::map<std::string, std::shared_ptr<SourceFile>> includes_;
    std::map<std::string, std::string> binaries_;
    std::map<std::string, PngTiles> pngs_;
    std::map<std::string, int64_t> symbols_;
    std::set<std::string> labels_;
    std::map<uint16_t, int> ramBlocks_;
    std::set<std::string> definedThisPass_;
    std::vector<std::string> errors_;
    std::vector<Diagnostic> diagnostics_;
    std::vector<std::string> dependencies_;
    std::set<std::string> dependencySet_;
    std::vector<uint8_t> rom_;
    std::vector<bool> written_;
    std::string title_;
    std::string curFile_;
    int curLine_ = 0;
    std::string scope_;
    int64_t romPc_ = 0;
    int64_t ramPc_ = kRamStart;
    bool inRam_ = false;
    bool final_ = false;
    bool changed_ = false;
};

}  // namespace

AsmResult assembleSource(const std::string& source, const std::string& name, const std::string& baseDir) {
    Assembler a;
    return a.run(source, name, baseDir, false);
}

AsmResult assembleFile(const std::string& path) {
    std::string text;
    if (!readFile(path, text)) {
        AsmResult r;
        r.errors.push_back(path + ": cannot read file");
        r.diagnostics.push_back({path, 0, "cannot read file"});
        r.dependencies.push_back(path);
        return r;
    }
    Assembler a;
    return a.run(text, path, dirOf(path), true);
}

CartridgeBuild buildCartridgeFromSource(const std::string& path, const std::string& titleOverride) {
    AsmResult res = assembleFile(path);
    CartridgeBuild b;
    b.errors = std::move(res.errors);
    b.diagnostics = std::move(res.diagnostics);
    b.dependencies = std::move(res.dependencies);
    b.symbols = std::move(res.symbols);
    b.labels = std::move(res.labels);
    b.ramBlocks = std::move(res.ramBlocks);
    if (res.ok && res.rom.size() < kMinRomSize) {
        const std::string msg = "program is empty; it needs at least the reset and vblank vectors";
        b.errors.push_back(path + ": " + msg);
        b.diagnostics.push_back({path, 0, msg});
    } else if (res.ok) {
        std::string title = titleOverride.empty() ? (res.title.empty() ? stem(path) : res.title) : titleOverride;
        if (title.size() > kCartTitleSize) title.resize(kCartTitleSize);
        b.title = title;
        b.file = buildCartridge(title, res.rom);
        b.ok = true;
    }
    return b;
}

}  // namespace cobble
