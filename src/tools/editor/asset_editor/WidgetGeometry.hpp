#pragma once
namespace Editor {
struct WidgetGeometry {
    static std::string scalar(double n) {
        char buf[48];
        return {buf, std::to_chars(buf, buf + sizeof(buf), n, std::chars_format::general, 7).ptr};
    }

    static auto calculate(const auto& source, int i, float dx, float dy, float dw, float dh, float width,
                          float height) {
        std::map<std::string, std::string> change;
        if (source.named()) {
            auto pair = [&](const char* key, double a, double b) {
                auto input = Alpha::Json::Codec{}.parse(source.value(i, key));
                if (input)
                    if (auto* list = input->template getIf<Alpha::Json::Array>(); list && list->size() == 2) {
                        auto read = [](auto& v) {
                            return std::visit(
                                [](auto& x) -> double {
                                    if constexpr (std::is_arithmetic_v<std::remove_cvref_t<decltype(x)>>)
                                        return x;
                                    return 0;
                                },
                                v.data);
                        };
                        a = read((*list)[0]);
                        b = read((*list)[1]);
                    }
                return std::pair{a, b};
            };
            auto [x, y] = pair("position", 0, 0);
            auto [px, py] = pair("pivot", .5, .5);
            auto [w, h] = pair("sizeDelta", 0, 0);
            change["position"] = scalar(x + dx + dw * px) + "," + scalar(y - dy - dh * (1 - py));
            if (dw || dh) change["sizeDelta"] = scalar(w + dw) + "," + scalar(h + dh);
        } else {
            if (dx || dw) change["x"] = scalar(source.number(i, "x") + dx + dw * source.number(i, "pivotX"));
            if (dy || dh) change["y"] = scalar(source.number(i, "y") + dy + dh * source.number(i, "pivotY"));
            if (dw) change["width"] = scalar(source.number(i, "width", width) + dw);
            if (dh) change["height"] = scalar(source.number(i, "height", height) + dh);
        }
        return change;
    }
};
}
