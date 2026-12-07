#include "live_source.h"

bool LiveSource::open(const std::string& path) {
    close();
    path_ = path;
    return build(true);
}

void LiveSource::close() {
    path_.clear();
    watcher_.stop();
    cartridge_ = {};
    symbols_ = {};
    diagnostics_.clear();
    dependencies_.clear();
    lastOk_ = false;
    hasGood_ = false;
}

bool LiveSource::poll(double now) {
    if (!active() || !watcher_.poll(now)) return false;
    build(false);
    return true;
}

bool LiveSource::rebuild() {
    if (!active()) return false;
    return build(false);
}

bool LiveSource::build(bool freshWatch) {
    const cobble::CartridgeBuild b = cobble::buildCartridgeFromSource(path_);
    dependencies_ = b.dependencies;
    // The source itself is always watched, even if the build could not get as far as reading it.
    std::vector<std::string> watched = b.dependencies;
    if (watched.empty()) watched.push_back(path_);
    if (freshWatch) watcher_.watch(watched);
    else watcher_.update(watched);

    lastOk_ = false;
    diagnostics_ = b.diagnostics;
    if (b.ok) {
        cobble::Cartridge cart;
        std::string error;
        if (cobble::parseCartridge(b.file, cart, error)) {
            cartridge_ = std::move(cart);
            symbols_ = SymbolTable(b.symbols, b.labels, b.ramBlocks);
            lastOk_ = hasGood_ = true;
            diagnostics_.clear();
        } else {
            diagnostics_.push_back({path_, 0, "the assembled cartridge is not valid: " + error});
        }
    }
    return lastOk_;
}
