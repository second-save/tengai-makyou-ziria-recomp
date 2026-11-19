// Runtime entry: maps guest memory, loads the user's XEX, and jumps to the recompiled entry point.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#include <sys/mman.h>

#include <image.h>
#include "kernel.h"

extern PPCFuncMapping PPCFuncMappings[];

static const uint32_t kStackBase = 0x70000000; // guest stack region, grows down
static const uint32_t kStackSize = 0x40000;    // from the XEX header
static const uint32_t kPcrAddress = 0x7FFF0000; // r13 block (per-thread data), zeroed for now

[[noreturn]] void UnimplementedImport(const char* name, PPCContext& ctx)
{
    fprintf(stderr, "UNIMPLEMENTED IMPORT: %s (lr=%08X r3=%08X r4=%08X r5=%08X)\n",
        name, uint32_t(ctx.lr), ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
    exit(2);
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        fprintf(stderr, "usage: %s <path to default.xex>\n", argv[0]);
        return 1;
    }

    std::ifstream file(argv[1], std::ios::binary);
    if (!file)
    {
        fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    std::vector<uint8_t> xex((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    Image image = Image::ParseImage(xex.data(), xex.size());
    fprintf(stderr, "image: base %zX size %X entry %zX data %p\n", image.base, image.size, image.entry_point, (void*)image.data.get());
    if (image.base != PPC_IMAGE_BASE || image.size != PPC_IMAGE_SIZE)
    {
        fprintf(stderr, "this is not the executable the code was generated from (base %zX size %X)\n", image.base, image.size);
        return 1;
    }

    // Full 4 GB guest address space; pages are only committed when touched.
    auto* base = static_cast<uint8_t*>(mmap(nullptr, PPC_MEMORY_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0));
    if (base == MAP_FAILED)
    {
        perror("mmap");
        return 1;
    }
    // The section table lists .reloc past the end of the loaded image: copy only what the image holds.
    for (const auto& section : image.sections)
    {
        size_t offset = section.base - image.base;
        if (offset < image.size)
            memcpy(base + section.base, section.data, std::min<size_t>(section.size, image.size - offset));
    }
    fprintf(stderr, "mapped at %p\n", (void*)base);

    size_t count = 0;
    for (; PPCFuncMappings[count].host != nullptr; count++)
        PPC_LOOKUP_FUNC(base, PPCFuncMappings[count].guest) = PPCFuncMappings[count].host;

    PPCContext ctx{};
    ctx.r1.u64 = kStackBase + kStackSize - 0x100;
    ctx.r13.u64 = kPcrAddress;
    ctx.fpscr.loadFromHost();

    fprintf(stderr, "loaded: %zu functions, entry %08zX\n", count, image.entry_point);
    (PPC_LOOKUP_FUNC(base, image.entry_point))(ctx, base);
    fprintf(stderr, "entry point returned\n");
    return 0;
}
