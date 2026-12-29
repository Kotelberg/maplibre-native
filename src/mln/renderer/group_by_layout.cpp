#include <mln/renderer/group_by_layout.hpp>
#include <mln/style/conversion/stringify.hpp>
#include <mln/util/rapidjson.hpp>

#include <rapidjson/writer.h>
#include <rapidjson/stringbuffer.h>

#include <unordered_map>

namespace mln {

std::string layoutKey(const style::Layer::Impl& impl) {
    using namespace style::conversion;

    rapidjson::StringBuffer s;
    rapidjson::Writer<rapidjson::StringBuffer> writer(s);

    writer.StartArray();
    writer.Uint64(reinterpret_cast<uint64_t>(impl.getTypeInfo()));
    writer.String(impl.source);
    writer.String(impl.sourceLayer);
    writer.Double(impl.minZoom);
    writer.Double(impl.maxZoom);
    writer.Uint(static_cast<uint32_t>(impl.visibility));
    stringify(writer, impl.filter);
    impl.stringifyLayout(writer);
    writer.EndArray();

    return s.GetString();
}

} // namespace mln
