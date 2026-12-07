// Keeps docs/cobble.md and the emulator in step: reads the opcode tables of section 1.9 straight
// out of the document and compares every opcode's mnemonic, length and cycle count with what the
// CPU actually does (and with the assembler/disassembler table). Opcodes the document does not list,
// or lists as reserved, must make the CPU fault.
//
// The document is read when the test runs, so editing it needs no rebuild: just run the tests.
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "cpu.h"
#include "isa.h"

namespace {

const char* kDocPath = COBBLE_SOURCE_DIR "/docs/cobble.md";

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return "";
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

// Removes markdown decoration (backticks, emphasis) from a cell.
std::string plain(const std::string& cell) {
    std::string out;
    for (char c : cell) {
        if (c != '`' && c != '*') out += c;
    }
    return trim(out);
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Splits a markdown table row into cells; "\|" is a literal bar inside a cell.
std::vector<std::string> splitRow(const std::string& line) {
    std::vector<std::string> cells;
    std::string cur;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '\\' && i + 1 < line.size() && line[i + 1] == '|') {
            cur += '|';
            ++i;
        } else if (line[i] == '|') {
            cells.push_back(trim(cur));
            cur.clear();
        } else {
            cur += line[i];
        }
    }
    cells.push_back(trim(cur));
    // A row "| a | b |" splits into "", "a", "b", "": drop the outer empties.
    if (!cells.empty() && cells.front().empty()) cells.erase(cells.begin());
    if (!cells.empty() && cells.back().empty()) cells.pop_back();
    return cells;
}

std::string hex2(int v) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "$%02X", v);
    return buf;
}

std::string setText(const std::set<int>& s) {
    std::string out;
    for (int v : s) out += (out.empty() ? "" : " / ") + std::to_string(v);
    return out.empty() ? "(none)" : out;
}

struct DocEntry {
    int line = 0;            // 1-based line in the document
    bool reserved = false;
    std::string mnemonic;    // upper case; empty for reserved rows
    std::set<int> lengths;   // "2 / 3" -> {2, 3}
    std::set<int> cycles;
};

// Parses "1" or "2 / 3" into a set. Returns false if the cell is neither.
bool parseNumbers(const std::string& cell, std::set<int>& out) {
    std::stringstream in(plain(cell));
    std::string part;
    while (std::getline(in, part, '/')) {
        part = trim(part);
        if (part.empty() || part.find_first_not_of("0123456789") != std::string::npos) return false;
        out.insert(std::stoi(part));
    }
    return !out.empty();
}

// Reads the opcode tables of section 1.9. Problems with the document's own format go to `problems`.
std::map<int, DocEntry> parseOpcodeTables(const std::string& doc, const std::string& name,
                                          std::vector<std::string>& problems) {
    std::vector<std::string> lines;
    {
        std::stringstream in(doc);
        std::string l;
        while (std::getline(in, l)) lines.push_back(l);
    }
    size_t start = lines.size();
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].rfind("### 1.9", 0) == 0) {
            start = i;
            break;
        }
    }
    std::map<int, DocEntry> entries;
    if (start == lines.size()) {
        problems.push_back(name + ": no section starting with \"### 1.9\" (the opcode table) found");
        return entries;
    }

    static const std::regex opcodeRe(R"(^\$([0-9A-Fa-f]{2})(?:\s*(?:–|-|\.\.)\s*\$([0-9A-Fa-f]{2})|\+([rp]))?$)");
    int tables = 0;
    for (size_t i = start + 1; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        if (l.rfind("## ", 0) == 0 || l.rfind("---", 0) == 0) break;  // end of section 1.9
        if (l.rfind("|", 0) != 0) continue;
        const auto header = splitRow(l);
        int colOp = -1, colSyntax = -1, colLen = -1, colCyc = -1;
        for (int c = 0; c < int(header.size()); ++c) {
            const std::string h = lower(plain(header[size_t(c)]));
            if (h == "opcode") colOp = c;
            if (h == "syntax") colSyntax = c;
            if (h == "len") colLen = c;
            if (h == "cyc") colCyc = c;
        }
        const std::string where = name + ":" + std::to_string(i + 1);
        if (colOp < 0) {
            problems.push_back(where + ": table without an Opcode column in section 1.9");
        } else if (colSyntax < 0 || colLen < 0 || colCyc < 0) {
            problems.push_back(where + ": opcode table needs Syntax, Len and Cyc columns");
        } else {
            ++tables;
        }
        // Skip the header and separator, then read rows until the table ends.
        size_t r = i + 2;
        for (; r < lines.size() && lines[r].rfind("|", 0) == 0; ++r) {
            if (colOp < 0 || colSyntax < 0 || colLen < 0 || colCyc < 0) continue;
            const std::string rowWhere = name + ":" + std::to_string(r + 1);
            const auto cells = splitRow(lines[r]);
            if (int(cells.size()) <= std::max({colOp, colSyntax, colLen, colCyc})) {
                problems.push_back(rowWhere + ": row has too few cells");
                continue;
            }
            std::smatch m;
            const std::string opText = plain(cells[size_t(colOp)]);
            if (!std::regex_match(opText, m, opcodeRe)) {
                problems.push_back(rowWhere + ": cannot read opcode \"" + opText +
                                   "\" (expected $XX, $XX+r, $XX+p or $XX–$YY)");
                continue;
            }
            int first = std::stoi(m[1].str(), nullptr, 16);
            int last = first;
            if (m[2].matched) last = std::stoi(m[2].str(), nullptr, 16);
            if (m[3].matched) last = first + (m[3].str() == "r" ? 7 : 3);
            if (last < first || last > 0xFF) {
                problems.push_back(rowWhere + ": bad opcode range " + opText);
                continue;
            }

            DocEntry e;
            e.line = int(r + 1);
            for (const auto& c : cells) e.reserved |= lower(plain(c)) == "reserved";
            const std::string lenText = plain(cells[size_t(colLen)]);
            const std::string cycText = plain(cells[size_t(colCyc)]);
            if (e.reserved) {
                if (!lenText.empty() || !cycText.empty()) {
                    problems.push_back(rowWhere + ": reserved row " + opText + " should leave Len and Cyc empty");
                }
            } else {
                const std::string syntax = plain(cells[size_t(colSyntax)]);
                e.mnemonic = syntax.substr(0, syntax.find_first_of(" ,"));
                for (char& c : e.mnemonic) c = char(std::toupper(static_cast<unsigned char>(c)));
                if (!parseNumbers(lenText, e.lengths)) {
                    problems.push_back(rowWhere + ": " + opText + " has no readable Len (\"" + lenText + "\")");
                }
                if (!parseNumbers(cycText, e.cycles)) {
                    problems.push_back(rowWhere + ": " + opText + " has no readable Cyc (\"" + cycText + "\")");
                }
            }
            for (int op = first; op <= last; ++op) {
                auto it = entries.find(op);
                if (it != entries.end()) {
                    problems.push_back(rowWhere + ": opcode " + hex2(op) + " is already listed on line " +
                                       std::to_string(it->second.line));
                    continue;
                }
                entries[op] = e;
            }
        }
        i = r;
    }
    if (tables == 0) problems.push_back(name + ": no opcode tables found in section 1.9");
    return entries;
}

// What the CPU does with one opcode, over a range of operand bytes and flag values.
struct Observed {
    bool executes = false;      // at least one variant ran without faulting
    std::set<int> lengths;      // bytes fetched from the instruction stream
    std::set<int> cycles;
    std::set<int> isaLengths;   // lengths the disassembler/assembler table gives for the same bytes
    std::string isaMnemonic;    // empty if the disassembler does not know the opcode
};

// 64 KiB of plain memory that remembers which instruction bytes the CPU fetched.
class RecordingBus : public cobble::Bus {
public:
    static constexpr uint16_t kCode = 0x0100;
    std::array<uint8_t, 0x10000> mem{};
    int highestFetched = -1;

    uint8_t read(uint16_t addr) override {
        if (addr >= kCode && addr < kCode + 8) highestFetched = std::max(highestFetched, addr - kCode);
        return mem[addr];
    }
    void write(uint16_t addr, uint8_t value) override { mem[addr] = value; }
};

Observed observe(int opcode) {
    Observed o;
    RecordingBus bus;
    // Second bytes: register/pair 0 everywhere, then the other pointer modes ([w0+], [w0-], [w0+off]).
    // Further operand bytes point at $70xx, far from the code, as do all pairs ($8000) and SP ($9000),
    // so data accesses never touch the instruction bytes being counted.
    for (uint8_t second : {0x00, 0x04, 0x08, 0x0C}) {
        for (int flags = 0; flags < 16; ++flags) {  // every combination of C, Z, N, V
            bus.mem[RecordingBus::kCode] = uint8_t(opcode);
            bus.mem[RecordingBus::kCode + 1] = second;
            bus.mem[RecordingBus::kCode + 2] = 0x70;
            bus.mem[RecordingBus::kCode + 3] = 0x70;
            bus.highestFetched = -1;

            cobble::Cpu cpu;
            for (int p = 0; p < 4; ++p) cpu.setPair(p, 0x8000);
            cpu.sp = 0x9000;
            cpu.pc = RecordingBus::kCode;
            cpu.f = uint8_t(flags);
            const int cycles = cpu.step(bus);
            if (cpu.faulted) continue;

            o.executes = true;
            o.lengths.insert(bus.highestFetched + 1);
            o.cycles.insert(cycles);
            const auto peek = [&bus](uint16_t a) { return bus.mem[a]; };
            const cobble::Disassembly d = cobble::disassemble(peek, RecordingBus::kCode);
            o.isaLengths.insert(d.valid ? d.length : 0);
        }
    }
    const auto peek = [&bus](uint16_t a) { return bus.mem[a]; };
    bus.mem[RecordingBus::kCode] = uint8_t(opcode);
    const std::string text = cobble::disassemble(peek, RecordingBus::kCode).text;
    if (text.rfind("???", 0) != 0) o.isaMnemonic = text.substr(0, text.find(' '));
    return o;
}

// Compares the document with the emulator. Returns one message per disagreement.
std::vector<std::string> checkSpecTables(const std::string& doc, const std::string& name) {
    std::vector<std::string> problems;
    const std::map<int, DocEntry> entries = parseOpcodeTables(doc, name, problems);

    for (int op = 0; op < 256; ++op) {
        const Observed o = observe(op);
        const auto it = entries.find(op);
        const bool listed = it != entries.end() && !it->second.reserved;
        const std::string where = it != entries.end() ? name + ":" + std::to_string(it->second.line) : name;

        if (!listed) {
            const char* how = it == entries.end() ? "does not list" : "marks as reserved";
            if (o.executes) {
                problems.push_back(where + ": " + hex2(op) + ": the document " + how +
                                   " this opcode, but the CPU executes it (length " + setText(o.lengths) +
                                   ", cycles " + setText(o.cycles) + ")");
            }
            if (!o.isaMnemonic.empty()) {
                problems.push_back(where + ": " + hex2(op) + ": the document " + how +
                                   " this opcode, but the assembler knows it as " + o.isaMnemonic);
            }
            continue;
        }

        const DocEntry& e = it->second;
        const std::string head = where + ": " + hex2(op) + " " + e.mnemonic + ": ";
        if (!o.executes) {
            problems.push_back(head + "the document lists this opcode, but the CPU faults on it");
            continue;
        }
        if (e.lengths != o.lengths) {
            problems.push_back(head + "Len says " + setText(e.lengths) + ", the CPU reads " + setText(o.lengths) +
                               " bytes");
        }
        if (e.cycles != o.cycles) {
            problems.push_back(head + "Cyc says " + setText(e.cycles) + ", the CPU takes " + setText(o.cycles) +
                               " cycles");
        }
        if (o.isaLengths != o.lengths) {
            problems.push_back(head + "the assembler/disassembler table gives length " + setText(o.isaLengths) +
                               " but the CPU reads " + setText(o.lengths));
        }
        if (e.mnemonic != o.isaMnemonic) {
            problems.push_back(head + "the assembler calls this opcode " +
                               (o.isaMnemonic.empty() ? std::string("nothing (unknown)") : o.isaMnemonic));
        }
    }
    return problems;
}

std::string readDoc() {
    std::ifstream in(kDocPath, std::ios::binary);
    REQUIRE_MESSAGE(in, "cannot read " << kDocPath);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Replaces the first occurrence of `from` in the document (which must exist).
std::string edited(std::string doc, const std::string& from, const std::string& to) {
    const size_t at = doc.find(from);
    REQUIRE_MESSAGE(at != std::string::npos, "test edit not found in the document: " << from);
    return doc.replace(at, from.size(), to);
}

bool mentions(const std::vector<std::string>& problems, const std::string& fragment) {
    for (const auto& p : problems) {
        if (p.find(fragment) != std::string::npos) return true;
    }
    return false;
}

}  // namespace

TEST_CASE("docs/cobble.md opcode tables match the emulator") {
    const std::vector<std::string> problems = checkSpecTables(readDoc(), "docs/cobble.md");
    for (const std::string& p : problems) FAIL_CHECK(p);
}

TEST_CASE("the opcode table check notices drift") {
    const std::string doc = readDoc();
    const std::string name = "cobble.md";
    // These cases edit the real document and count the problems that appear, so they only make sense
    // while it matches the emulator; otherwise the test above already reports what is wrong.
    if (!checkSpecTables(doc, name).empty()) {
        MESSAGE("skipped: docs/cobble.md does not match the emulator (see the failures above)");
        return;
    }

    SUBCASE("a wrong cycle count") {
        const auto p = checkSpecTables(
            edited(doc, "| `CALL a16`    | 3   | 6   |", "| `CALL a16`    | 3   | 5   |"), name);
        CHECK(p.size() == 1);
        CHECK(mentions(p, "$09 CALL: Cyc says 5, the CPU takes 6 cycles"));
    }
    SUBCASE("a wrong length") {
        const auto p = checkSpecTables(
            edited(doc, "| `LD r, #imm8`       | 2   | 2   |", "| `LD r, #imm8`       | 3   | 2   |"), name);
        CHECK(p.size() == 8);  // one per register
        CHECK(mentions(p, "$40 LD: Len says 3, the CPU reads 2 bytes"));
    }
    SUBCASE("a branch losing its taken/not-taken cycles") {
        const auto p = checkSpecTables(edited(doc, "| `BZ rel`   | 2   | 2 / 3 |", "| `BZ rel`   | 2   | 2     |"), name);
        CHECK(mentions(p, "$11 BZ: Cyc says 2, the CPU takes 2 / 3 cycles"));
    }
    SUBCASE("an implemented opcode missing from the document") {
        const size_t at = doc.find("| `$C0+r` |");
        REQUIRE(at != std::string::npos);
        std::string without = doc;
        without.erase(at, doc.find('\n', at) - at + 1);
        const auto p = checkSpecTables(without, name);
        CHECK(p.size() == 16);  // 8 opcodes: the CPU runs them and the assembler knows them
        CHECK(mentions(p, "$C3: the document does not list this opcode, but the CPU executes it"));
    }
    SUBCASE("a documented opcode the CPU does not have") {
        const auto p = checkSpecTables(
            edited(doc, "| `$0E`–`$0F` |               | *reserved*    |     |     | |",
                   "| `$0E`  |                    | `BEEP`        | 1   | 1   | |\n"
                   "| `$0F`  |                    | *reserved*    |     |     | |"),
            name);
        CHECK(p.size() == 1);
        CHECK(mentions(p, "$0E BEEP: the document lists this opcode, but the CPU faults on it"));
    }
    SUBCASE("a renamed mnemonic") {
        const auto p = checkSpecTables(edited(doc, "`SWAP r`", "`NIB r`"), name);
        CHECK(mentions(p, "$C0 NIB: the assembler calls this opcode SWAP"));
    }
    SUBCASE("an opcode listed twice") {
        const auto p = checkSpecTables(
            edited(doc, "| `$1F`  |            |", "| `$1E`  |            |"), name);
        CHECK(mentions(p, "opcode $1E is already listed"));
    }
    SUBCASE("a table without Len and Cyc") {
        const auto p = checkSpecTables(
            edited(doc, "| Opcode | Syntax     | Len | Cyc   |", "| Opcode | Syntax     | Size | Time  |"), name);
        CHECK(mentions(p, "opcode table needs Syntax, Len and Cyc columns"));
    }
}
