#include "src/ng/PortableTar.h"
#include <vector>
int main(int argc, char** argv) {
    if (argc != 4) return 2;
    FILE* in = fopen(argv[1], "rb");
    FILE* out = fopen(argv[3], "wb");
    if (!in || !out) return 2;
    fseek(in, 0, SEEK_END);
    std::vector<char> data(ftell(in));
    rewind(in);
    if (fread(data.data(),1,data.size(),in)!=data.size()) return 2;
    fclose(in);
    bool ok = ExtractPortableTar(data.data(),data.size(),argv[2],out);
    return fclose(out) == 0 && ok ? 0 : 1;
}
