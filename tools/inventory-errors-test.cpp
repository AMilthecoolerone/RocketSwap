#include "backend/InventoryErrors.h"
#include <cassert>
#include <iostream>
int main() {
    using rs::backend::InventoryFailure;
    assert(InventoryFailure("progress\n{\"success\":false,\"message\":\"Save CRC failed\"}\n") == "Save CRC failed");
    assert(InventoryFailure("{\"error\":\"OneDrive is offline\"}") == "OneDrive is offline");
    assert(InventoryFailure("PermissionError: denied").find("permissions") != std::string::npos);
    assert(InventoryFailure("No Rocket League save was found").find("OneDrive") != std::string::npos);
    assert(InventoryFailure("helper crashed").find("closed") == std::string::npos);
    assert(InventoryFailure("{\"error\":7}").find("RS-I01") != std::string::npos);
    assert(InventoryFailure("{\"error\":7}").find("Repair") == std::string::npos);
    std::cout << "PASS: inventory error classification and structured helper errors\n";
}
