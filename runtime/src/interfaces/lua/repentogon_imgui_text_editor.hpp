#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace isaac::runtime::imgui_text {

// Positions are Unicode scalar indices, never UTF8 bytes or UTF16 halves.
struct Range { std::size_t begin{}, end{}; };
struct TextPosition { std::size_t line{}, column{}; };
struct Viewport {
    std::size_t firstLine{}, firstColumn{}, visibleLines{1}, visibleColumns{40};
};
struct LineView {
    // data() is null-terminated for native text drawing; valid until the next edit.
    std::string_view text{""};
    std::size_t begin{}, end{}, index{};
};
struct Ticket {
    std::uint64_t owner{}, revision{}, request{};
    friend bool operator==(const Ticket&, const Ticket&) = default;
};
struct KeyboardRequest {
    Ticket ticket;
    std::size_t begin{}, end{};
    // Engine Open takes one UTF16 unit in each U32 slot, including a final 0.
    std::u32string initialUnits;
};
enum class BeginResult { Ready, Busy, SelectionTooLong, ContainsNul, InvalidLimit };
enum class ApplyResult { Stale, Cancelled, Unchanged, Changed, InvalidText };
enum class KeyboardLaunchResult { Opened, Busy, Unavailable, InvalidRequest };
enum class KeyboardResultStatus { Confirmed, Cancelled, InvalidText, MissingCompletion };
struct KeyboardCompletion {
    Ticket ticket;
    KeyboardResultStatus status{KeyboardResultStatus::Cancelled};
    std::string text;
};
// Install/reset the bridge on the game thread. Native completion never calls
// Lua; the frontend drains take() from its own game-update path.
struct KeyboardPort {
    KeyboardLaunchResult (*launch)(const KeyboardRequest&){};
    bool (*take)(KeyboardCompletion&){};
    void (*reset)(){};
};
inline KeyboardPort g_KeyboardPort{};
inline void SetKeyboardPort(KeyboardPort port) noexcept { g_KeyboardPort = port; }
inline KeyboardPort Keyboard() noexcept { return g_KeyboardPort; }
inline constexpr std::size_t kKeyboardUnits = 500;
inline std::atomic<std::uint64_t> g_NextIdentity{1};
inline std::uint64_t NextIdentity() noexcept {
    return g_NextIdentity.fetch_add(1, std::memory_order_relaxed);
}
inline std::size_t Utf8Width(char32_t value) noexcept {
    return value < 0x80 ? 1 : value < 0x800 ? 2 : value < 0x10000 ? 3 : 4;
}
inline std::size_t Utf16Width(char32_t value) noexcept { return value > 0xffff ? 2 : 1; }
inline bool DecodeUtf8(std::string_view input, std::u32string& output) {
    output.clear();
    for (std::size_t i = 0; i < input.size();) {
        const auto first = static_cast<unsigned char>(input[i++]);
        char32_t value{};
        unsigned following{};
        char32_t minimum{};
        if (first < 0x80) value = first;
        else if (first >= 0xc2 && first <= 0xdf) { value = first & 0x1f; following = 1; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { value = first & 0x0f; following = 2; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { value = first & 7; following = 3; minimum = 0x10000; }
        else return false;
        if (following > input.size() - i) return false;
        for (unsigned j = 0; j < following; ++j) {
            const auto next = static_cast<unsigned char>(input[i++]);
            if ((next & 0xc0) != 0x80) return false;
            value = (value << 6) | (next & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
        output.push_back(value);
    }
    return true;
}
inline std::string EncodeUtf8(std::u32string_view input) {
    std::string output;
    for (const auto value : input) {
        if (value < 0x80) output.push_back(static_cast<char>(value));
        else if (value < 0x800) {
            output.push_back(static_cast<char>(0xc0 | (value >> 6)));
            output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
        } else if (value < 0x10000) {
            output.push_back(static_cast<char>(0xe0 | (value >> 12)));
            output.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
            output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
        } else {
            output.push_back(static_cast<char>(0xf0 | (value >> 18)));
            output.push_back(static_cast<char>(0x80 | ((value >> 12) & 0x3f)));
            output.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
            output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
        }
    }
    return output;
}
// Bounded conversion of the engine's widened UTF16 result. A non-null empty
// string is valid; cancellation is represented separately by a null pointer.
inline bool DecodeKeyboardUnits(const char32_t* units, std::size_t capacity, std::string& output) {
    if (!units) return false;
    std::u32string scalars;
    for (std::size_t i = 0; i < capacity; ++i) {
        char32_t value = units[i];
        if (!value) { output = EncodeUtf8(scalars); return true; }
        if (value > 0xffff || (value >= 0xdc00 && value <= 0xdfff)) return false;
        if (value >= 0xd800 && value <= 0xdbff) {
            if (++i >= capacity) return false;
            const auto low = units[i];
            if (low < 0xdc00 || low > 0xdfff) return false;
            value = 0x10000 + ((value - 0xd800) << 10) + (low - 0xdc00);
        }
        scalars.push_back(value);
    }
    return false;
}

class Session {
public:
    Session() noexcept = default;
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    Session(Session&& other) noexcept { Swap(other); }
    Session& operator=(Session&& other) noexcept {
        if (this != &other) { Session incoming(std::move(other)); Swap(incoming); }
        return *this;
    }
    bool Reset(std::string_view utf8, bool multiline) {
        std::u32string decoded;
        if (!DecodeUtf8(utf8, decoded) || (!multiline && HasNewline(decoded))) return false;
        owner_ = NextIdentity(); revision_ = 0; pending_ = {};
        multiline_ = multiline; text_ = std::move(decoded);
        caret_ = anchor_ = text_.size(); preferredColumn_ = kNoColumn;
        view_ = {}; Rebuild(); EnsureCaretVisible(); return true;
    }
    bool SetText(std::string_view utf8) {
        if (utf8 == utf8_) return false; // unchanged Render/UpdateData: no decoding/allocation
        std::u32string decoded;
        if (!DecodeUtf8(utf8, decoded) || (!multiline_ && HasNewline(decoded)) || decoded == text_) return false;
        text_ = std::move(decoded); ++revision_; CancelKeyboard();
        caret_ = std::min(caret_, Size()); anchor_ = std::min(anchor_, Size());
        preferredColumn_ = kNoColumn; Rebuild(); EnsureCaretVisible(); return true;
    }
    std::string_view Text() const noexcept { return utf8_; }
    std::size_t Size() const noexcept { return text_.size(); }
    std::size_t Caret() const noexcept { return caret_; }
    std::size_t Anchor() const noexcept { return anchor_; }
    bool Multiline() const noexcept { return multiline_; }
    std::uint64_t Owner() const noexcept { return owner_; }
    Range Selection() const noexcept { return {std::min(caret_,anchor_),std::max(caret_,anchor_)}; }
    std::size_t LineCount() const noexcept { return lines_.empty() ? 1 : lines_.size(); }
    std::size_t ByteOffset(std::size_t scalar) const noexcept {
        return offsets_.empty() ? 0 : offsets_[std::min(scalar,Size())];
    }
    TextPosition Position() const noexcept {
        if (lines_.empty()) return {};
        const auto next = std::upper_bound(lines_.begin(),lines_.end(),caret_);
        const auto line = static_cast<std::size_t>(next-lines_.begin()-1);
        return {line,caret_-lines_[line]};
    }
    LineView Line(std::size_t index) const noexcept {
        if (index >= LineCount()) return {};
        const auto first = lines_.empty() ? 0 : lines_[index];
        const auto last = index+1<LineCount() ? lines_[index+1]-1 : Size();
        return {std::string_view(renderLines_).substr(ByteOffset(first),ByteOffset(last)-ByteOffset(first)),first,last,index};
    }
    LineView VisibleLine(std::size_t row) const noexcept {
        return row < view_.visibleLines ? Line(view_.firstLine+row) : LineView{};
    }
    const Viewport& View() const noexcept { return view_; }
    void SetViewport(std::size_t rows, std::size_t columns) noexcept {
        view_.visibleLines = std::max<std::size_t>(1,rows);
        view_.visibleColumns = std::max<std::size_t>(1,columns);
        EnsureCaretVisible();
    }
    void Scroll(int rows, int columns = 0) noexcept {
        view_.firstLine = Shift(view_.firstLine, rows, LastFirstLine());
        view_.firstColumn = Shift(view_.firstColumn, columns, LastFirstColumn());
    }
    void Select(std::size_t anchor, std::size_t caret) noexcept {
        const auto a = std::min(anchor,Size()), c = std::min(caret,Size());
        if (a != anchor_ || c != caret_) CancelKeyboard();
        anchor_ = a; caret_ = c; preferredColumn_ = kNoColumn; EnsureCaretVisible();
    }
    void MoveHorizontal(int delta, bool extend = false) noexcept {
        if (!delta) return;
        const auto selected = Selection();
        const auto next = !extend && selected.begin != selected.end
            ? (delta < 0 ? selected.begin : selected.end) : Shift(caret_,delta,Size());
        Select(extend ? anchor_ : next,next);
    }
    void MoveVertical(int delta, bool extend = false) noexcept {
        if (!delta) return;
        const auto position = Position();
        if (preferredColumn_ == kNoColumn) preferredColumn_ = position.column;
        const auto line = Line(Shift(position.line,delta,LineCount()-1));
        const auto next = line.begin + std::min(preferredColumn_,line.end-line.begin);
        if (next != caret_ || (!extend && anchor_ != next)) CancelKeyboard();
        caret_ = next; if (!extend) anchor_ = next;
        EnsureCaretVisible();
    }
    void MoveLineBoundary(bool end, bool extend = false) noexcept {
        const auto line = Line(Position().line);
        const auto next = end ? line.end : line.begin;
        Select(extend ? anchor_ : next,next);
    }
    bool Insert(std::string_view utf8) {
        std::u32string decoded;
        if (!DecodeUtf8(utf8,decoded) || (!multiline_ && HasNewline(decoded))) return false;
        return Replace(Selection(),decoded);
    }
    bool InsertNewline() { return multiline_ && Insert("\n"); }
    bool Backspace() {
        auto range = Selection();
        if (range.begin == range.end) { if (!range.begin) return false; --range.begin; }
        return Replace(range,{});
    }
    bool DeleteForward() {
        auto range = Selection();
        if (range.begin == range.end) { if (range.end == Size()) return false; ++range.end; }
        return Replace(range,{});
    }
    BeginResult BeginKeyboard(KeyboardRequest& request, std::size_t maxUnits = kKeyboardUnits) {
        if (!maxUnits || maxUnits > kKeyboardUnits) return BeginResult::InvalidLimit;
        if (pending_.request) return BeginResult::Busy;
        auto range = Selection();
        const bool selected = range.begin != range.end;
        if (!selected) {
            const auto line = multiline_ ? Line(Position().line) : Line(0);
            range = {line.begin,line.end};
            // Segment long lines at scalar boundaries. The chosen segment is
            // explicit in the request; the rest of the document is untouched.
            auto begin = range.begin;
            while (begin < range.end) {
                auto end = begin;
                std::size_t units{};
                while (end < range.end && units + Utf16Width(text_[end]) <= maxUnits)
                    units += Utf16Width(text_[end++]);
                if (end == begin) return BeginResult::InvalidLimit;
                if (caret_ < end || end == range.end) { range = {begin,end}; break; }
                begin = end;
            }
        }
        std::size_t units{};
        for (auto i = range.begin; i < range.end; ++i) {
            if (!text_[i]) return BeginResult::ContainsNul;
            units += Utf16Width(text_[i]);
        }
        if (units > maxUnits) return BeginResult::SelectionTooLong;
        KeyboardRequest next{};
        next.begin = range.begin; next.end = range.end;
        next.initialUnits.reserve(units+1);
        for (auto i = range.begin; i < range.end; ++i) {
            const auto value = text_[i];
            if (value <= 0xffff) next.initialUnits.push_back(value);
            else {
                next.initialUnits.push_back(0xd800 + ((value-0x10000)>>10));
                next.initialUnits.push_back(0xdc00 + ((value-0x10000)&0x3ff));
            }
        }
        next.initialUnits.push_back(0);
        next.ticket = {owner_,revision_,NextIdentity()};
        pending_ = next.ticket; pendingRange_ = range;
        request = std::move(next); return BeginResult::Ready;
    }
    bool Matches(const Ticket& ticket) const noexcept {
        return ticket.request && ticket == pending_ && ticket.owner == owner_ && ticket.revision == revision_;
    }
    bool KeyboardPending() const noexcept { return pending_.request != 0; }
    Range KeyboardRange() const noexcept { return pending_.request ? pendingRange_ : Selection(); }
    void CancelKeyboard() noexcept { pending_ = {}; }
    ApplyResult Apply(const Ticket& ticket, bool confirmed, std::string_view utf8) {
        if (!Matches(ticket)) return ApplyResult::Stale;
        pending_ = {};
        if (!confirmed) return ApplyResult::Cancelled;
        std::u32string decoded;
        if (!DecodeUtf8(utf8,decoded) || (!multiline_ && HasNewline(decoded))) return ApplyResult::InvalidText;
        return Replace(pendingRange_,decoded) ? ApplyResult::Changed : ApplyResult::Unchanged;
    }

private:
    static constexpr auto kNoColumn = std::numeric_limits<std::size_t>::max();
    std::uint64_t owner_{NextIdentity()}, revision_{};
    Ticket pending_{};
    Range pendingRange_{};
    std::u32string text_;
    std::string utf8_, renderLines_;
    std::vector<std::size_t> offsets_, lines_;
    std::size_t caret_{}, anchor_{}, preferredColumn_{kNoColumn}, maximumColumns_{};
    bool multiline_{};
    Viewport view_{};
    static bool HasNewline(std::u32string_view text) noexcept {
        return text.find_first_of(U"\r\n") != std::u32string_view::npos;
    }
    static std::size_t Shift(std::size_t value, int delta, std::size_t maximum) noexcept {
        const auto amount = delta < 0 ? -static_cast<std::int64_t>(delta) : static_cast<std::int64_t>(delta);
        if (delta < 0) return static_cast<std::uint64_t>(amount) > value ? 0 : value-static_cast<std::size_t>(amount);
        return std::min(maximum,value+std::min(maximum-value,static_cast<std::size_t>(amount)));
    }
    std::size_t LastFirstLine() const noexcept {
        return LineCount() > view_.visibleLines ? LineCount()-view_.visibleLines : 0;
    }
    std::size_t LastFirstColumn() const noexcept {
        // Include the insertion caret just beyond the final glyph.
        return maximumColumns_ >= view_.visibleColumns ? maximumColumns_-view_.visibleColumns+1 : 0;
    }
    void EnsureCaretVisible() noexcept {
        const auto position = Position();
        if (position.line < view_.firstLine) view_.firstLine = position.line;
        else if (position.line-view_.firstLine >= view_.visibleLines)
            view_.firstLine = position.line-view_.visibleLines+1;
        if (position.column < view_.firstColumn) view_.firstColumn = position.column;
        else if (position.column-view_.firstColumn >= view_.visibleColumns)
            view_.firstColumn = position.column-view_.visibleColumns+1;
        view_.firstLine = std::min(view_.firstLine,LastFirstLine());
        view_.firstColumn = std::min(view_.firstColumn,LastFirstColumn());
    }
    void Rebuild() {
        utf8_ = EncodeUtf8(text_);
        renderLines_ = utf8_;
        std::replace(renderLines_.begin(),renderLines_.end(),'\n','\0');
        offsets_.clear(); lines_.clear(); offsets_.push_back(0); lines_.push_back(0);
        std::size_t bytes{}, column{}; maximumColumns_ = 0;
        for (std::size_t i = 0; i < Size(); ++i) {
            bytes += Utf8Width(text_[i]); offsets_.push_back(bytes);
            if (text_[i] == U'\n') {
                maximumColumns_ = std::max(maximumColumns_,column);
                column = 0; lines_.push_back(i+1);
            } else ++column;
        }
        maximumColumns_ = std::max(maximumColumns_,column);
    }
    bool Replace(Range range, std::u32string_view replacement) {
        const bool changed = std::u32string_view(text_).substr(range.begin,range.end-range.begin) != replacement;
        CancelKeyboard();
        if (changed) {
            text_.replace(range.begin,range.end-range.begin,replacement);
            ++revision_; Rebuild();
        }
        caret_ = anchor_ = range.begin+replacement.size(); preferredColumn_ = kNoColumn;
        EnsureCaretVisible(); return changed;
    }
    void Swap(Session& other) noexcept {
        using std::swap;
        swap(owner_,other.owner_); swap(revision_,other.revision_);
        swap(pending_,other.pending_); swap(pendingRange_,other.pendingRange_);
        swap(text_,other.text_); swap(utf8_,other.utf8_); swap(renderLines_,other.renderLines_); swap(offsets_,other.offsets_); swap(lines_,other.lines_);
        swap(caret_,other.caret_); swap(anchor_,other.anchor_); swap(preferredColumn_,other.preferredColumn_);
        swap(maximumColumns_,other.maximumColumns_); swap(multiline_,other.multiline_); swap(view_,other.view_);
    }
};

} // namespace isaac::runtime::imgui_text
