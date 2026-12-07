#include "listing.h"

#include "isa.h"

std::vector<ListingLine> buildListing(const std::function<uint8_t(uint16_t)>& read, uint16_t from, int maxLines,
                                      const SymbolTable* symbols) {
    std::vector<ListingLine> lines;
    cobble::AddressNamer namer;
    if (symbols) namer = [symbols](uint16_t a) { return symbols->operandName(a); };

    uint16_t addr = from;
    while (int(lines.size()) < maxLines) {
        if (symbols) {
            const std::vector<std::string> labels = symbols->labelsAt(addr);
            // Leave out labels that would be cut off from their instruction.
            if (!labels.empty() && int(lines.size() + labels.size()) < maxLines) {
                for (const std::string& name : labels) {
                    ListingLine l;
                    l.isLabel = true;
                    l.addr = addr;
                    l.text = name + ":";
                    lines.push_back(l);
                }
            } else if (!labels.empty() && !lines.empty()) {
                break;
            }
        }
        const cobble::Disassembly d = cobble::disassemble(read, addr, namer);
        ListingLine l;
        l.addr = addr;
        l.text = d.text;
        l.length = d.length;
        l.valid = d.valid;
        lines.push_back(l);
        addr = uint16_t(addr + d.length);
    }
    return lines;
}
