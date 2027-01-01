// The Chainsaw of FLUDD Weapons as corners (raw SmsCorner): g++ -std=c++11 -I<fludd-weapons>/sdk/include saw_dump.cpp; run it in the folder for saw_body.bin, saw_chain0.bin, saw_chain1.bin
#include "../../../fludd-weapons/src/saw.h"
static void out(const char* n, const std::vector<SmsCorner>& c) { FILE* f = fopen(n, "wb"); fwrite(c.data(), sizeof(SmsCorner), c.size(), f); fclose(f); }
int main() { out("saw_body.bin", saw::bodyModel()), out("saw_chain0.bin", saw::chainModel(0)), out("saw_chain1.bin", saw::chainModel(1)); }
