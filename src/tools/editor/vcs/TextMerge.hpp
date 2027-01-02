#pragma once
#include "TextDiff.hpp"
#include <algorithm>
#include <utility>

namespace Editor::Vcs {
// Align both revisions against the same ancestor. Only genuinely overlapping
// changes require a choice. Adjacent line replacements stay independent.
class TextMerge {
public:
    enum class Choice { Pending, Local, Incoming, Ancestor };
    struct Conflict {
        std::size_t offset{};
        unsigned line{};
        std::string original, left, right;
        Choice choice{Choice::Pending};
    };
private:
    using Edit = TextDiff::Edit;
    using Text = std::string_view;
    using Edits = std::span<const Edit>;
    std::string common_;
    std::vector<Conflict> conflicts_;
    std::size_t remaining_{};

    static std::string apply(Text base, std::size_t begin, std::size_t end, Edits edits) {
        std::string out;
        for (auto& edit : edits) {
            out.append(base.substr(begin,edit.begin-begin));
            out.append(edit.replacement);
            begin=edit.end;
        }
        out.append(base.substr(begin,end-begin));
        return out;
    }

    void combine(Text base, Edits a, Edits b) {
        std::size_t cursor{};
        while (!a.empty() || !b.empty()) {
            // A zero-width insertion precedes a replacement starting on
            // the same boundary. Two insertions there must be compared.
            auto key=[](const Edit& e){ return std::pair{e.begin,e.end}; };
            const auto& first = b.empty() || (!a.empty() && key(a.front())<=key(b.front())) ?
                                a.front() : b.front();
            const auto begin=first.begin;
            auto end=first.end;
            std::size_t i{},j{};
            bool unterminated{};
            auto include=[&](Edits list, std::size_t& count) {
                while (count<list.size()) {
                    const auto& e=list[count];
                    const bool insertion=e.begin==e.end;
                    if (e.begin>end || (e.begin==end && !(insertion && (begin==end || unterminated)))) break;
                    // Dropping the final newline conflicts with appending
                    // a line. Never silently concatenate the two lines.
                    if (!insertion && !e.replacement.empty() && !e.replacement.ends_with('\n')) unterminated=true;
                    end=std::max(end,e.end);
                    ++count;
                }
            };
            for (;;) {
                const auto previous=end;
                const auto before=i+j;
                include(a,i);
                include(b,j);
                if (end==previous && before==i+j) break;
            }
            const auto original=base.substr(begin,end-begin);
            common_.append(base.substr(cursor,begin-cursor));
            if (!i || !j) {
                // A non-overlapping edit contains no unchanged fragments.
                common_.append(!i?b.front().replacement:a.front().replacement);
            } else {
                auto left=apply(base,begin,end,a.first(i));
                auto right=apply(base,begin,end,b.first(j));
                if (left==right || right==original) common_.append(left);
                else if (left==original) common_.append(right);
                else conflicts_.push_back({common_.size(),first.line,std::string(original),
                                           std::move(left),std::move(right)});
            }
            cursor=end;
            a=a.subspan(i);
            b=b.subspan(j);
        }
        common_.append(base.substr(cursor));
        remaining_=conflicts_.size();
    }
public:
    bool load(Text left, Text right, Text base) {
        *this=TextMerge{};
        if (!TextDiff::mergeable(left) || !TextDiff::mergeable(right) || !TextDiff::mergeable(base)) return false;
        if (left==right || right==base) common_=left;
        else if (left==base) common_=right;
        else combine(base,TextDiff::edits(base,left),TextDiff::edits(base,right));
        return true;
    }
    const auto& conflicts() const { return conflicts_; }
    bool ready() const { return remaining_==0; }
    std::size_t remaining() const { return remaining_; }
    void choose(std::size_t index, Choice choice) {
        if (index>=conflicts_.size()) return;
        auto& entry=conflicts_[index];
        if (entry.choice==Choice::Pending) --remaining_;
        if (choice==Choice::Pending) ++remaining_;
        entry.choice=choice;
    }
    Alpha::Engine::Result<std::string> resolve() const {
        if (!ready()) return Alpha::Engine::fail("Choose a revision for each conflict");
        std::string text;
        text.reserve(common_.size());
        std::size_t offset{};
        for (auto& item : conflicts_) {
            text.append(common_,offset,item.offset-offset);
            text.append(item.choice==Choice::Local ? item.left :
                        item.choice==Choice::Incoming ? item.right : item.original);
            offset=item.offset;
        }
        text.append(common_,offset);
        return text;
    }
};
} // namespace Editor::Vcs
