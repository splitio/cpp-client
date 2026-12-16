#include "junit.hpp"

#include <cstdint>
#include <cstdio>
#include <fstream>

namespace split_test {

namespace {

bool IsContinuation(const std::string& text, std::size_t index) {
    return index < text.size() && (static_cast<unsigned char>(text[index]) & 0xC0) == 0x80;
}

// The length of the well-formed UTF-8 sequence starting at `text[i]` (RFC 3629: no overlong forms, no
// surrogates, nothing above U+10FFFF), or 0 when the bytes there are not one.
std::size_t Utf8SequenceLength(const std::string& text, std::size_t i) {
    const unsigned char lead = static_cast<unsigned char>(text[i]);
    if (lead < 0x80) return 1;
    if (lead >= 0xC2 && lead <= 0xDF) return IsContinuation(text, i + 1) ? 2 : 0;
    if (lead >= 0xE0 && lead <= 0xEF) {
        if (!IsContinuation(text, i + 1) || !IsContinuation(text, i + 2)) return 0;
        const unsigned char second = static_cast<unsigned char>(text[i + 1]);
        if (lead == 0xE0 && second < 0xA0) return 0;
        if (lead == 0xED && second > 0x9F) return 0;
        return 3;
    }
    if (lead >= 0xF0 && lead <= 0xF4) {
        if (!IsContinuation(text, i + 1) || !IsContinuation(text, i + 2) || !IsContinuation(text, i + 3)) return 0;
        const unsigned char second = static_cast<unsigned char>(text[i + 1]);
        if (lead == 0xF0 && second < 0x90) return 0;
        if (lead == 0xF4 && second > 0x8F) return 0;
        return 4;
    }
    return 0;
}

std::uint32_t DecodeCodePoint(const std::string& text, std::size_t i, std::size_t length) {
    const auto lead = static_cast<unsigned char>(text[i]);
    if (length == 1) return lead;
    std::uint32_t codepoint = lead & (0x7FU >> length);
    for (std::size_t offset = 1; offset < length; ++offset) {
        codepoint = (codepoint << 6) | (static_cast<unsigned char>(text[i + offset]) & 0x3FU);
    }
    return codepoint;
}

bool IsXmlCodePoint(std::uint32_t codepoint) {
    const bool noncharacter = (codepoint >= 0xFDD0 && codepoint <= 0xFDEF) || (codepoint & 0xFFFE) == 0xFFFE;
    const bool allowed = codepoint == 0x09 || codepoint == 0x0A || codepoint == 0x0D ||
                         (codepoint >= 0x20 && codepoint <= 0xD7FF) || (codepoint >= 0xE000 && codepoint <= 0xFFFD) ||
                         (codepoint >= 0x10000 && codepoint <= 0x10FFFF);
    return allowed && !noncharacter;
}

const char* MarkupEscape(char c) {
    switch (c) {
        case '&': return "&amp;";
        case '<': return "&lt;";
        case '>': return "&gt;";
        case '"': return "&quot;";
        case '\'': return "&apos;";
        default: return nullptr;
    }
}

bool IsXmlControl(char c) {
    const unsigned char byte = static_cast<unsigned char>(c);
    return byte < 0x20 && c != '\t' && c != '\n' && c != '\r';
}

// The first line of `text`, which JUnit viewers show as the failure headline.
std::string FirstLine(const std::string& text) { return text.substr(0, text.find('\n')); }

std::string Seconds(double seconds) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.6f", seconds);
    return buffer;
}

void AppendCase(std::string& out, const std::string& suite, const CaseResult& result) {
    out += "    <testcase classname=\"" + EscapeXml(suite) + "\" name=\"" + EscapeXml(result.name) + "\" time=\"" +
           Seconds(result.seconds) + "\"";
    if (!result.failure.empty()) {
        out += ">\n      <failure message=\"" + EscapeXml(FirstLine(result.failure)) + "\">" +
               EscapeXml(result.failure) + "</failure>\n    </testcase>\n";
    } else if (result.skipped) {
        out += ">\n      <skipped message=\"" + EscapeXml(result.skip_message) + "\"/>\n    </testcase>\n";
    } else {
        out += "/>\n";
    }
}

}  // namespace

std::string EscapeXml(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const char c = text[i];
        if (const char* escaped = MarkupEscape(c)) {
            out += escaped;
            ++i;
        } else if (IsXmlControl(c)) {
            out += '?';
            ++i;
        } else if (const std::size_t length = Utf8SequenceLength(text, i); length > 0) {
            if (IsXmlCodePoint(DecodeCodePoint(text, i, length))) {
                out.append(text, i, length);
            } else {
                out += '?';
            }
            i += length;
        } else {
            out += '?';
            ++i;
        }
    }
    return out;
}

std::string FormatJunit(const std::string& suite, const std::vector<CaseResult>& results) {
    std::size_t failures = 0;
    std::size_t skipped = 0;
    double seconds = 0;
    for (const auto& result : results) {
        if (!result.failure.empty()) {
            ++failures;
        } else if (result.skipped) {
            ++skipped;
        }
        seconds += result.seconds;
    }
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<testsuites>\n";
    out += "  <testsuite name=\"" + EscapeXml(suite) + "\" tests=\"" + std::to_string(results.size()) +
           "\" failures=\"" + std::to_string(failures) + "\" errors=\"0\" skipped=\"" + std::to_string(skipped) +
           "\" time=\"" + Seconds(seconds) + "\">\n";
    for (const auto& result : results) AppendCase(out, suite, result);
    out += "  </testsuite>\n</testsuites>\n";
    return out;
}

bool WriteJunit(const std::string& path, const std::string& suite, const std::vector<CaseResult>& results) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file << FormatJunit(suite, results);
    return static_cast<bool>(file.flush());
}

}  // namespace split_test
