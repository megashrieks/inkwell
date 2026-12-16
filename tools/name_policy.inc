// Normalized token fingerprints, sorted for binary search.
constexpr u64 blocked_keys[] = {
    0x026f7568983161e0ull, 0x04bff5faf60ed12bull, 0x06ca3d690f279101ull, 0x08c84107b56ace3cull,
    0x0a118c690701d686ull, 0x10f1c6bf3c7eb917ull, 0x18bb1135cf932876ull, 0x1de23f9123d53a20ull,
    0x1f2f58fc34295057ull, 0x2946f62f35e90a83ull, 0x299f5e491429f0a9ull, 0x2abb77e1ed869e84ull,
    0x3d8926cd4bc72113ull, 0x435c4700edc9ea41ull, 0x4450163d4116a656ull, 0x462b331a36c3ac4aull,
    0x48a6766e7b352062ull, 0x498e1af3cb5504ecull, 0x4f7516c1e1b1f756ull, 0x5da9c1656bfe670eull,
    0x6c552d843d4899fbull, 0x6e5f9918fdd442dfull, 0x6e76610da0466a18ull, 0x732af592f2e75d8eull,
    0x748ef7eecba9c51full, 0x75900417044380a3ull, 0x7ad520fcda613990ull, 0x80b880068176206cull,
    0x8813c311d1691031ull, 0x8bab4ca041262f86ull, 0x9e2363bbc3d8b783ull, 0xa8a11d3dbb9f9b64ull,
    0xa8b12f92d18226d5ull, 0xac83f58b6e52a079ull, 0xaec66babeb9d3a7full, 0xb598765c172537b4ull,
    0xd6af76479676d02aull, 0xd8e1e08660c114a2ull, 0xdf98c95393633ea9ull, 0xe48e1e5cd3c87e1full,
    0xe855a9bafcb9aed5ull, 0xecc38f499f877140ull, 0xf5673216ec99e6f2ull, 0xfef2a2be11911358ull,
};

// Required exact blocks, including all whitespace except the platform line terminator.
Notice notices[] = {
    {"src/ui/theme.h", 0x938afbb2195ec76cull, 0xef7e7797fd7ec842ull, 6, true},  // #165-#167
    {"src/ui/components/common.h", 0xf2bb6937a56a8cf0ull, 0xf2bb6937a56a8cf0ull, 1, true},  // #168
    {"src/model/plugins/links.cpp", 0x04043e3ca7cacd40ull, 0x04043e3ca7cacd40ull, 1, false},  // Country-code domain
    {"src/ui/classes.cpp", 0xc542c2e7e889459bull, 0xaf5188d625b29044ull, 2, true},  // #165
    {"src/ui/classes.cpp", 0xbbf3b396889f1be3ull, 0xa0c2db1d4b7f4b9cull, 2, true},  // #168
};
