#pragma once
#include <Alpha/Engine/Cinematic.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <map>
#include <vector>

namespace Editor {
class DataSheet {
    using Value = Alpha::Json::Value;
    using Array = Alpha::Json::Array;
    using Object = Alpha::Json::Object;
    using Status = Alpha::Engine::Status;
    using Text = std::string_view;
    using Key = Alpha::Engine::SequenceKey;
    using Cue = Alpha::Engine::Cue;
    using Track = Alpha::Engine::SequenceTrack;
    std::map<unsigned,Track> routing_;
    Value root_;
    static std::string name(const Object& row, std::size_t i) {
        auto it = row.find("id");
        if (it != row.end())
            if (auto* id = it->second.getIf<std::string>()) return *id;
        return "#" + std::to_string(i + 1);
    }
    static bool numeric(const Value& v) {
        return v.getIf<std::int64_t>() || v.getIf<std::uint64_t>() || v.getIf<double>();
    }
    static bool scalar(const Value& v) {
        return numeric(v) || v.getIf<std::string>() || v.getIf<bool>();
    }
    static bool compatible(const Value& a, const Value& b) {
        return a.data.index() == b.data.index() || (a.getIf<double>() && numeric(b));
    }
public:
    enum class Kind { Table, Sequence, Dialogue, Save };
    struct Cell {
        std::string label;
        Value* value;
        std::size_t index;
        std::string text() const {
            if (auto* s = value->getIf<std::string>()) return *s;
            return Alpha::Json::Codec{}.serialize(*value).value_or("?");
        }
    };
    Kind kind{};
    std::vector<Cell> cells;
    std::vector<Key> keys;
    std::vector<Track> tracks;
    static constexpr Text channels[]{"Scalar","Camera X","Camera Y","Camera Z","Camera yaw","Camera pitch",
        "Camera FOV","Animation time","Animation speed","Animation clip","Audio gain","Audio pitch",
        "Audio trigger","UI X","UI Y","UI alpha","Event"};
    static_assert(std::size(channels)==1+unsigned(Cue::Event));
    DataSheet() = default;
    DataSheet(const DataSheet&) = delete;
    DataSheet& operator=(const DataSheet&) = delete;
    Status read(Text bytes, Kind mode) {
        if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
        auto json = Alpha::Json::Codec{}.parse(bytes);
        if (!json) return Alpha::Engine::fail(json.error());
        kind = mode;
        routing_.clear();
        if (kind==Kind::Sequence && json->getIf<Object>()) {
            auto* b=json->find("bindings");
            const auto* rows=b?b->getIf<Array>():nullptr;
            const auto* k=json->find("keys");
            if (!k || !rows || rows->size()>65536 || json->getIf<Object>()->size()!=2)
                return Alpha::Engine::fail("Expected bindings and keys");
            for (const auto& v:*rows) {
                auto number=[&](Text name) -> std::int64_t {
                    auto* field=v.find(name);
                    auto* n=field?field->getIf<std::int64_t>():nullptr;
                    return n?*n:-1;
                };
                auto id=number("track"), channel=number("channel"), target=number("target");
                if (id<0 || id>65535 || channel<0 || channel>int(Cue::Event) || target<0 || target>65535 ||
                    v.getIf<Object>()->size()!=3 ||
                    !routing_.emplace(unsigned(id),Track{static_cast<unsigned short>(id),Cue(channel),unsigned(target)}).second)
                    return Alpha::Engine::fail("Invalid or duplicate track binding");
            }
            root_=*k;
            auto status=refresh();
            if (status && routing_.size()!=tracks.size()) return Alpha::Engine::fail("One binding per track required");
            return status;
        }
        root_ = std::move(*json);
        return refresh();
    }
    Status refresh() {
        using Alpha::Engine::fail;
        keys.clear();
        cells.clear();
        if (kind == Kind::Dialogue || kind == Kind::Save) {
            auto collect = [&](auto&& self, Value& node, const std::string& path, Text field, int depth) -> bool {
                if (depth > 48 || cells.size() >= 65536) return false;
                if (auto* rows = node.getIf<Array>()) {
                    for (std::size_t i=0; i<rows->size(); ++i) {
                        auto& item = (*rows)[i];
                        auto* obj = item.getIf<Object>();
                        auto label = obj ? name(*obj, i) : std::to_string(i+1);
                        if (!self(self,item,path + "[" + label + "]",field,depth+1)) return false;
                    }
                } else if (auto* obj = node.getIf<Object>()) {
                    for (auto& [key, child] : *obj)
                        if (!self(self,child,path.empty() ? key : path + "." + key,key,depth+1)) return false;
                } else if (scalar(node) && (kind == Kind::Save || (node.getIf<std::string>() &&
                           (field=="name" || field=="text" || field=="sentences"))))
                    cells.push_back({path,&node,0});
                return true;
            };
            if (!collect(collect,root_,{}, {},0)) return fail("Too many fields or nesting levels");
            if (cells.empty()) return fail("No editable fields");
            return {};
        }
        auto* rows = root_.getIf<Array>();
        if (!rows || rows->empty() || rows->size() > 65536) return fail("Expected 1 to 65536 rows");
        const auto* schema = rows->front().getIf<Object>();
        if (!schema || schema->empty() || rows->size() * schema->size() > 131072)
            return fail("Expected a table of scalar records (up to 131072 cells)");
        for (std::size_t i = 0; i < rows->size(); ++i) {
            auto* row = (*rows)[i].getIf<Object>();
            if (!row || row->size() != schema->size()) return fail("Different columns in row " + std::to_string(i+1));
            for (auto& [key,value] : *row) {
                auto column = schema->find(key);
                if (column == schema->end() || !scalar(value) || !compatible(column->second,value))
                    return fail("Unexpected column type in row " + std::to_string(i+1) + " / " + key);
                cells.push_back({name(*row, i) + "  /  " + key,&value,i});
            }
        }
        return validate();
    }
    Status validate() {
        using Alpha::Engine::fail;
        if (kind != Kind::Sequence) return {};
        keys.clear();
        tracks.clear();
        if (!root_.getIf<Array>()) return fail("Expected a sequence");
        std::vector<Key> temp;
        for (const auto& v : *root_.getIf<Array>()) {
            Key key;
            auto number = [&](Text field, auto& out, int low, int high) {
                auto* cell = v.find(field);
                auto* n = cell ? cell->getIf<std::int64_t>() : nullptr;
                if (!n || *n < low || *n > high) return false;
                out = *n;
                return true;
            };
            if (!v.getIf<Object>() || v.getIf<Object>()->size()!=4 || !number("track",key.track,0,65535) ||
                !number("tick",key.tick,0,65535) || !number("value",key.value,-32768,32767) ||
                !number("mode",key.mode,0,2)) return fail("Expected track, tick, signed 16-bit value and mode 0-2");
            temp.push_back(key);
        }
        if (!Alpha::Engine::Sequence(temp.data(),unsigned(temp.size())).valid())
            return fail("Sort by track and tick. Keep events on separate tracks and avoid duplicate keys.");
        for (auto k:temp) {
            if (tracks.empty() || tracks.back().track!=k.track) {
                auto it=routing_.find(k.track);
                if (it==routing_.end() && !routing_.empty()) return fail("Use + Track to create a bound track");
                tracks.push_back(it!=routing_.end()?it->second:Track{k.track,k.mode==2?Cue::Event:Cue::Scalar,0});
            }
            auto t=tracks.back();
            if (t.discrete()!=(k.mode==2) || !Alpha::Engine::Cinematic::accepts(t,k.value))
                return fail("Invalid mode or value for "+std::string(channels[unsigned(t.channel)]));
        }
        keys = std::move(temp);
        return {};
    }
    Status edit(std::size_t index, Text text) {
        using Alpha::Engine::fail;
        if (index>=cells.size()) return fail("Missing field");
        auto& value = *cells[index].value;
        if (value.getIf<std::string>()) value = text;
        else {
            auto input = Alpha::Json::Codec{}.parse(text);
            if (!input || !compatible(value,*input)) return fail("Keep this column's type");
            if (value.getIf<double>() && input->getIf<std::int64_t>()) value = double(*input->getIf<std::int64_t>());
            else if (value.getIf<double>() && input->getIf<std::uint64_t>()) value = double(*input->getIf<std::uint64_t>());
            else value = std::move(*input);
        }
        return {};
    }
    Status changeRow(std::size_t index, bool remove) {
        using Alpha::Engine::fail;
        auto* rows = root_.getIf<Array>();
        if (!rows || index >= cells.size() || (kind != Kind::Table && kind != Kind::Sequence))
            return fail("Select a row");
        const auto i = cells[index].index;
        if (remove) {
            if (rows->size() < 2) return fail("Keep one row for the column types");
            if (kind==Kind::Sequence && !routing_.empty()) {
                auto* t=(*rows)[i].find("track");
                if (std::ranges::count_if(*rows,[&](const auto& v){return *v.find("track")==*t;})==1)
                    if (auto* n=t->getIf<std::int64_t>(); n && *n>=0 && *n<=65535) routing_.erase(unsigned(*n));
            }
            rows->erase(rows->begin()+i);
        } else {
            if (rows->size() >= 65536 || cells.size() + rows->front().getIf<Object>()->size() > 131072)
                return fail("Table is full");
            auto copy = (*rows)[i];
            rows->insert(rows->begin()+i+1, std::move(copy));
        }
        return refresh();
    }
    Status bindTrack(std::size_t row, Cue channel, unsigned target) {
        if (kind!=Kind::Sequence || row>=keys.size() || target>65535 || channel>Cue::Event)
            return Alpha::Engine::fail("Select a valid track and slot");
        Track next{keys[row].track,channel,target};
        for (auto k:keys) if (k.track==next.track && (next.discrete()!=(k.mode==2) ||
            !Alpha::Engine::Cinematic::accepts(next,k.value)))
            return Alpha::Engine::fail("Choose a compatible channel or adjust key values and modes");
        for (auto t:tracks) routing_[t.track]=t.track==next.track?next:t;
        return validate();
    }
    Status addTrack(Cue channel, unsigned target) {
        if (kind!=Kind::Sequence || keys.empty() || keys.size()>=32768 || keys.back().track==65535 ||
            target>65535 || channel>Cue::Event) return Alpha::Engine::fail("Check tracks, key count and target slot");
        for (auto t:tracks) routing_[t.track]=t;
        const auto id=static_cast<unsigned short>(keys.back().track+1);
        Track t{id,channel,target};
        routing_[id]=t;
        int value=channel==Cue::FieldOfView ? 60 : channel==Cue::WidgetAlpha ? 255 :
            channel==Cue::AudioPitch || channel==Cue::AudioGain || channel==Cue::AnimationSpeed ? 100 :
            channel==Cue::AudioTrigger ? 1 : 0;
        root_.getIf<Array>()->emplace_back(Object{{"track",int(id)},{"tick",0},{"value",value},{"mode",t.discrete()?2:1}});
        return refresh();
    }
    Status place(std::size_t row, unsigned tick, bool insert) {
        using Alpha::Engine::fail;
        if (kind!=Kind::Sequence || row>=keys.size() || tick>65535 || (insert && keys.size()>=32768))
            return fail("Invalid timeline position");
        auto k=keys[row];
        for (auto item:keys) if (item.track==k.track && item.tick==tick)
            return fail("A key already occupies this tick");
        auto& rows=*root_.getIf<Array>();
        if (!insert) { rows.erase(rows.begin()+row); keys.erase(keys.begin()+row); }
        const auto it=std::ranges::find_if(keys,[&](auto x){
            return x.track>k.track || (x.track==k.track && x.tick>tick);
        });
        rows.insert(rows.begin()+(it-keys.begin()),Object{{"track",int(k.track)},{"tick",int(tick)},
                    {"value",int(k.value)},{"mode",int(k.mode)}});
        return refresh();
    }
    Alpha::Engine::Result<std::string> encode() {
        if (auto status = validate(); !status) return Alpha::Engine::fail(status.error());
        if (!routing_.empty()) {
            Array bindings;
            for (auto t:tracks) bindings.emplace_back(Object{{"track",int(t.track)},{"channel",int(t.channel)},{"target",int(t.target)}});
            return Alpha::Json::Codec{}.serialize(Object{{"keys",root_},{"bindings",std::move(bindings)}});
        }
        return Alpha::Json::Codec{}.serialize(root_);
    }
    std::string rom() const {
        std::string output = "#pragma once\n#include <Alpha/Engine/Cinematic.hpp>\n"
            "namespace Project {\ninline constexpr Alpha::Engine::SequenceKey sequenceKeys[]{\n";
        for (auto k : keys) output += "    {" + std::to_string(k.track)+","+std::to_string(k.tick)+","+
            std::to_string(k.value)+","+std::to_string(k.mode)+"},\n";
        output += "};\ninline constexpr Alpha::Engine::Sequence sequence(sequenceKeys);\n"
            "static_assert(sequence.valid());\ninline constexpr Alpha::Engine::SequenceTrack tracks[]{\n";
        for (auto t:tracks) output+="    {"+std::to_string(t.track)+", Alpha::Engine::Cue("+
            std::to_string(unsigned(t.channel))+"), "+std::to_string(t.target)+"},\n";
        return output+"};\ninline constexpr Alpha::Engine::Cinematic cinematic(sequenceKeys,tracks);\n"
            "static_assert(cinematic.valid());\n}\n";
    }
};
}
