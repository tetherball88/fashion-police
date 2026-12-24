#pragma once

namespace FashionPolice {

    // Registers the `fashionpolice` (short alias `fpdebug`) console command using an unused
    // retail-stripped Bethesda debug command slot. Safe to call during kDataLoaded.
    bool RegisterDebugConsoleCommand();

}  // namespace FashionPolice
