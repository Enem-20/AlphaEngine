#include <Alpha/Engine/MaterialDocument.hpp>

namespace {
using namespace Alpha::Engine;
constexpr AssetModule assets{assetDecoder<MaterialDocument::decode>(".mat")};
}
