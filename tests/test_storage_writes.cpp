#include "Check.h"
#include "prisma/rhi/ShaderBlob.h"
#include "prisma/rhi/vulkan/StorageWrites.h"

#include <stdlib.h>
#include <string.h>

#include "address_write.frag.h"
#include "count.frag.h"
#include "fill.comp.h"
#include "limits.frag.h"
#include "plain.vert.h"
#include "red.frag.h"
#include "storage.frag.h"
#include "storage.geom.h"
#include "storage.vert.h"
#include "storage_all_members.frag.h"
#include "storage_blocks.frag.h"
#include "storage_blocks_readonly.frag.h"
#include "storage_class.frag.h"
#include "storage_class_readonly.frag.h"
#include "storage_image.frag.h"
#include "storage_image_atomic.frag.h"
#include "storage_image_call.frag.h"
#include "storage_image_readonly.frag.h"
#include "storage_one_member.frag.h"
#include "storage_readonly.geom.h"
#include "storage_readonly.vert.h"
#include "storage_subpass.frag.h"
#include "storage_texels.frag.h"
#include "storage_texels_readonly.frag.h"
#include "storage_unmarked.frag.h"
#include "storage_unused.frag.h"
#include "store.frag.h"
#include "textured.frag.h"

namespace
{

bool writable(const prisma::ShaderBlob& blob)
{
    return prisma::declaresWritableStorage(blob.spirv, blob.spirvSize / 4);
}

// The scan of a copy that ends where the module does, so that a sanitizer sees a read past it.
void scanCopy(const std::uint32_t* words, std::uint32_t count, std::uint32_t at,
        std::uint32_t value)
{
    std::uint32_t* copy =
            static_cast<std::uint32_t*>(malloc(count ? count * sizeof(std::uint32_t) : 1));
    if (count) memcpy(copy, words, count * sizeof(std::uint32_t));
    if (at < count) copy[at] = value;
    prisma::declaresWritableStorage(copy, count);
    free(copy);
}

void checkCorrupt(const prisma::ShaderBlob& blob)
{
    const std::uint32_t* words = blob.spirv;
    const std::uint32_t count = blob.spirvSize / 4;
    for (std::uint32_t length = 0; length <= count; ++length) scanCopy(words, length, length, 0);
    for (std::uint32_t i = 5; i < count; ++i)
        for (std::uint32_t value: { 0u, 1u, words[3], 0x00010000u | (words[i] & 0xFFFFu),
                 0xFFFF0000u | (words[i] & 0xFFFFu), 0xFFFFFFFFu })
            scanCopy(words, count, i, value);
    for (std::uint32_t bound = 0; bound <= words[3]; ++bound) scanCopy(words, count, 3, bound);
    scanCopy(words, count, 3, 0x400000u);
    scanCopy(words, count, 3, 0xFFFFFFFFu);
}

} // namespace

int main()
{
    CHECK(writable(store_frag));
    CHECK(writable(count_frag));
    CHECK(writable(storage_unmarked_frag));
    CHECK(!writable(storage_frag));
    CHECK(!writable(limits_frag));
    CHECK(writable(storage_one_member_frag));
    CHECK(!writable(storage_all_members_frag));
    CHECK(writable(storage_blocks_frag));
    CHECK(!writable(storage_blocks_readonly_frag));
    CHECK(writable(storage_class_frag));
    CHECK(!writable(storage_class_readonly_frag));

    CHECK(writable(storage_image_frag));
    CHECK(!writable(storage_image_readonly_frag));
    CHECK(writable(storage_image_atomic_frag));
    CHECK(writable(storage_image_call_frag));
    CHECK(writable(fill_comp));
    CHECK(writable(storage_texels_frag));
    CHECK(!writable(storage_texels_readonly_frag));
    CHECK(!writable(storage_subpass_frag));

    CHECK(!writable(storage_unused_frag));
    CHECK(!writable(plain_vert));
    CHECK(!writable(red_frag));
    CHECK(!writable(textured_frag));
    CHECK(!writable(address_write_frag));

    CHECK(writable(storage_vert));
    CHECK(!writable(storage_readonly_vert));
    CHECK(writable(storage_geom));
    CHECK(!writable(storage_readonly_geom));

    checkCorrupt(count_frag);
    checkCorrupt(storage_image_call_frag);
    checkCorrupt(storage_blocks_frag);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
