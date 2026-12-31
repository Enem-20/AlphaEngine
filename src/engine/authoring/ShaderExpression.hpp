#pragma once
#include <Alpha/Engine/Authoring/ShaderGraph.hpp>
#include <Alpha/Json/Decimal.hpp>
#include <numbers>

namespace Alpha::Engine::Authoring::Shaders {

// Expressions lower to the same typed operations as ordinary nodes. Source text never becomes Slang.
class Expression {
    Graph& graph_;
    Text text_;
    std::array<int,2> input_;
    int parameter_{};
    std::size_t pos_{};
    std::string error_;

    void spaces() {
        while (pos_<text_.size() && (text_[pos_]==' ' || text_[pos_]=='\t')) ++pos_;
    }
    bool take(char c) {
        spaces();
        if (pos_>=text_.size() || text_[pos_]!=c) return false;
        ++pos_;
        return true;
    }
    int reject(Text reason) {
        if (error_.empty()) error_=std::string(reason)+" at column "+std::to_string(pos_+1);
        return 0;
    }
    int emit(Op op,int a=0,int b=0,Vector values={}) {
        if (!error_.empty()) return 0;
        if (!a && !b)
            for (auto& n : graph_.nodes)
                if (n.op==op && n.values==values) return n.id;
        const int id=graph_.add(op,0,0,a,b);
        if (!id) return reject("Expression exceeds the 64-node budget");
        graph_.nodes.back().values=values;
        return id;
    }
    int literal(float v) { return emit(Op::Literal,0,0,{v,v,v,v}); }
    int call(Text name,unsigned depth) {
        struct Builtin { Text name; Op op; int count; };
        static constexpr Builtin functions[]{
            {"sin",Op::Sine,1},{"cos",Op::Cosine,1},{"abs",Op::Absolute,1},{"sqrt",Op::Root,1},
            {"frac",Op::Fraction,1},{"saturate",Op::Clamp,1},{"invert",Op::Invert,1},
            {"min",Op::Minimum,2},{"max",Op::Maximum,2},{"pow",Op::Power,2},{"dot",Op::Dot,2},
            {"lerp",Op::Blend,3},{"clamp",Op::Clamp,3}
        };
        auto* fn=std::ranges::find(functions,name,&Builtin::name);
        if (fn==std::end(functions) || !take('(')) return reject("Unknown expression name");
        int args[3]{};
        for (int i=0;i<fn->count;++i) {
            if (i && !take(',')) return reject("Missing function argument");
            if (!(args[i]=sum(depth+1))) return 0;
        }
        if (!take(')')) return reject("Expected closing parenthesis");
        if (fn->count!=3) return emit(fn->op,args[0],args[1]);
        if (name=="clamp") return emit(Op::Minimum,emit(Op::Maximum,args[0],args[1]),args[2]);
        return emit(Op::Add,args[0],emit(Op::Multiply,emit(Op::Subtract,args[1],args[0]),args[2]));
    }
    int primary(unsigned depth) {
        if (depth>20) return reject("Expression nesting exceeds 20");
        if (take('-')) return emit(Op::Subtract,literal(0),primary(depth+1));
        if (take('+')) return primary(depth+1);
        if (take('(')) {
            int result=sum(depth+1);
            return take(')') ? result : reject("Expected closing parenthesis");
        }
        const auto first=pos_;
        while (pos_<text_.size()) {
            auto c=text_[pos_];
            if ((c<'A' || c>'Z') && (c<'a' || c>'z')) break;
            ++pos_;
        }
        if (first==pos_) {
            auto start=text_.data()+pos_;
            float value{};
            auto result=Alpha::Json::detail::from_chars(start,text_.data()+text_.size(),value);
            if (result.ec!=std::errc{} || !std::isfinite(value) || std::abs(value)>10000)
                return reject("Expected A, B, P or a finite number up to 10000");
            pos_+=std::size_t(result.ptr-start);
            return literal(value);
        }
        auto name=text_.substr(first,pos_-first);
        if (name=="A" || name=="B") {
            int id=input_[name=="B"];
            if (!id) return reject(name=="A" ? "Connect input A" : "Connect input B");
            return id;
        }
        if (name=="P") return parameter_;
        if (name=="uv") return emit(Op::UV);
        if (name=="tint") return emit(Op::Tint);
        if (name=="normal") return emit(Op::Normal);
        if (name=="pi") return literal(std::numbers::pi_v<float>);
        return call(name,depth);
    }
    int component(unsigned depth) {
        int id=primary(depth);
        if (!id || !take('.')) return id;
        constexpr Text channels="xyzwrgba";
        auto index=pos_<text_.size() ? channels.find(text_[pos_]) : Text::npos;
        if (index==Text::npos) return reject("Expected one channel x, y, z, w, r, g, b or a");
        ++pos_;
        Vector mask{};
        mask[index%4]=1;
        return emit(Op::Dot,id,emit(Op::Literal,0,0,mask));
    }
    int product(unsigned depth) {
        int id=component(depth);
        while (id) {
            if (take('*')) id=emit(Op::Multiply,id,component(depth));
            else if (take('/')) id=emit(Op::Divide,id,component(depth));
            else break;
        }
        return id;
    }
    int sum(unsigned depth) {
        int id=product(depth);
        while (id) {
            if (take('+')) id=emit(Op::Add,id,product(depth));
            else if (take('-')) id=emit(Op::Subtract,id,product(depth));
            else break;
        }
        return id;
    }
public:
    Expression(Graph& graph,Text text,std::array<int,2> input,int parameter)
        : graph_(graph),text_(text),input_(input),parameter_(parameter) {}
    Result<int> compile() {
        if (text_.empty() || text_.size()>512) return fail("Expected an expression of 1 to 512 bytes");
        auto id=sum(0);
        spaces();
        if (pos_!=text_.size()) reject("Unexpected expression token");
        if (!error_.empty()) return fail(error_);
        return id;
    }
};
}
