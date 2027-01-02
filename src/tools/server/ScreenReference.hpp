#pragma once
#include <Alpha/Engine/Authoring/DebugStream.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <chrono>
#include <span>

namespace Alpha::Server {
// AlphaServer owns an isolated stream for the lifetime of the check process.
// Use the same off-screen renderer as embedded Game View.
class ScreenReference {
    using Path = std::filesystem::path;
    using Stream = Engine::Authoring::DebugStream;
    Path folder_;
    Stream stream_;
    static int publish(const Path& path) {
#ifdef _WIN32
        return _wputenv_s(L"ALPHA_GAME_VIEW",path.c_str());
#else
        return path.empty() ? unsetenv("ALPHA_GAME_VIEW") : setenv("ALPHA_GAME_VIEW",path.c_str(),1);
#endif
    }
public:
    ~ScreenReference() {
        if (folder_.empty()) return;
        publish({});
        stream_.close();
        std::error_code ec;
        std::filesystem::remove(folder_,ec);
    }
    Engine::Status start() {
        if (!Stream::location().empty()) return Engine::fail("A Game View stream is already active");
        std::error_code ec;
        auto dir = std::filesystem::temp_directory_path(ec);
        if (ec) return Engine::fail("No temporary directory for GPU capture");
        auto name = "alpha-screen-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        auto candidate = dir / name;
        if (!std::filesystem::create_directory(candidate,ec)) return Engine::fail("Cannot reserve a GPU capture directory");
        folder_ = std::move(candidate);
        if (auto s = stream_.create(folder_); !s) return s;
        if (publish(folder_)) return Engine::fail("Cannot attach GPU capture");
        return {};
    }
    // Canonical 32-bit BGRA bitmap, bottom-up. Alpha is ignored on window surfaces.
    static std::string bitmap(std::span<const std::uint8_t> pixels, unsigned w, unsigned h) {
        if (!w || !h || w > Stream::maxWidth || h > Stream::maxHeight || pixels.size() != w*h*4) return {};
        std::string out(54 + pixels.size(), '\0');
        auto put = [&](unsigned at, unsigned v) {
            for (unsigned n=0; n<4; ++n) out[at+n] = char(v >> (8*n));
        };
        out[0]='B'; out[1]='M';
        put(2,unsigned(out.size())); put(10,54); put(14,40); put(18,w); put(22,h);
        put(26,1u | (32u<<16)); put(34,w*h*4);
        auto p = out.data()+54;
        for (unsigned row=h; row; --row) {
            auto in = pixels.data() + 4*w*(row-1);
            for (unsigned x=0; x<w; ++x,in+=4) {
                *p++ = char(in[2]); *p++ = char(in[1]); *p++ = char(in[0]); *p++ = char(255);
            }
        }
        return out;
    }
    static Engine::Status compare(std::string_view old, std::string_view now, unsigned tolerance) {
        if (now.size() < 58 || (now.size()-54)%4 || old.size()!=now.size() || old.substr(0,54)!=now.substr(0,54))
            return Engine::fail("Different screen dimensions or bitmap format");
        unsigned changed{}, maxDelta{};
        for (std::size_t i=54; i<now.size(); i+=4) {
            unsigned delta{};
            for (unsigned c=0;c<3;++c)
                delta=std::max(delta,unsigned(std::abs(int(std::uint8_t(now[i+c]))-int(std::uint8_t(old[i+c])))));
            changed += delta>tolerance;
            maxDelta=std::max(maxDelta,delta);
        }
        if (changed) return Engine::fail(std::to_string(changed)+" pixels differ, peak RGB delta "+std::to_string(maxDelta));
        return {};
    }
    Engine::Status finish(const Path& path, bool record, unsigned tolerance) {
        std::span<const std::uint8_t> pixels;
        unsigned w{},h{};
        if (!stream_.read(pixels,w,h)) return Engine::fail("Renderer did not publish a GPU frame");
        auto out=bitmap(pixels,w,h);
        if (out.empty()) return Engine::fail("Invalid readback dimensions");
        if (record) return Engine::createDocumentFile(path,out);
        std::error_code ec;
        if (std::filesystem::file_size(path,ec)!=out.size() || ec) return Engine::fail("Missing or incompatible screen reference");
        auto old=Engine::readDocumentFile(path);
        if (!old) return Engine::fail(old.error());
        auto s=compare(*old,out,tolerance);
        if (!s) {
            auto dest=path;
            dest.replace_extension(".actual.bmp");
            if (auto save=Engine::createDocumentFile(dest,out); !save) s.error() += ". Cannot create .actual.bmp: " + save.error();
            else s.error() += ". See .actual.bmp";
        }
        return s;
    }
};
}
