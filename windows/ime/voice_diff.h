// Pure text diff summary for voice cleanup comparison (PLAN-027 T-04).
#pragma once

#include <algorithm>
#include <string>
#include <vector>

namespace autoime {

struct VoiceDiffSummary {
  size_t hunks = 0;
  std::wstring text;
};

inline std::vector<std::wstring> DiffUnits(const std::wstring& s) {
  std::vector<std::wstring> out;
  auto is_alnum = [](wchar_t c) {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
           (c >= L'0' && c <= L'9') || c == L'_' || c == L'.';
  };
  for (size_t i = 0; i < s.size(); ++i) {
    if (is_alnum(s[i])) {
      std::wstring run(1, s[i]);
      while (i + 1 < s.size() && is_alnum(s[i + 1])) run.push_back(s[++i]);
      out.push_back(run);
    } else {
      out.emplace_back(1, s[i]);
    }
  }
  return out;
}

inline std::wstring JoinUnits(const std::vector<std::wstring>& u, size_t a, size_t b) {
  std::wstring s;
  for (size_t i = a; i < b && i < u.size(); ++i) s += u[i];
  return s;
}

inline std::wstring Shorten(const std::wstring& s, size_t max_chars) {
  if (s.size() <= max_chars) return s;
  std::wstring t = s.substr(0, max_chars - 1);
  t += L"…";
  return t;
}

inline VoiceDiffSummary BuildVoiceDiffSummary(const std::wstring& original,
                                             const std::wstring& cleaned) {
  VoiceDiffSummary out;
  if (original == cleaned) {
    out.text = L"差异：无（整理稿与原稿一致）";
    return out;
  }
  const auto a = DiffUnits(original);
  const auto b = DiffUnits(cleaned);
  size_t prefix = 0;
  while (prefix < a.size() && prefix < b.size() && a[prefix] == b[prefix]) ++prefix;
  size_t sa = a.size(), sb = b.size();
  while (sa > prefix && sb > prefix && a[sa - 1] == b[sb - 1]) { --sa; --sb; }

  struct Hunk { std::wstring old_s, new_s; };
  std::vector<Hunk> hunks;
  const size_t na = sa - prefix, nb = sb - prefix;
  if (na == 0 || nb == 0 || na > 600 || nb > 600) {
    hunks.push_back({JoinUnits(a, prefix, sa), JoinUnits(b, prefix, sb)});
  } else {
    std::vector<std::vector<int>> dp(na + 1, std::vector<int>(nb + 1, 0));
    for (size_t i = na; i-- > 0;) {
      for (size_t j = nb; j-- > 0;) {
        dp[i][j] = (a[prefix + i] == b[prefix + j])
                       ? (dp[i + 1][j + 1] + 1)
                       : (std::max)(dp[i + 1][j], dp[i][j + 1]);
      }
    }
    std::wstring cur_old, cur_new;
    auto flush = [&]() {
      if (!cur_old.empty() || !cur_new.empty()) {
        hunks.push_back({cur_old, cur_new});
        cur_old.clear();
        cur_new.clear();
      }
    };
    size_t i = 0, j = 0;
    while (i < na || j < nb) {
      if (i < na && j < nb && a[prefix + i] == b[prefix + j]) {
        flush();
        ++i;
        ++j;
      } else if (j < nb && (i == na || dp[i][j + 1] > dp[i + 1][j])) {
        cur_new += b[prefix + j++];
      } else if (i < na) {
        cur_old += a[prefix + i++];
      }
    }
    flush();
  }

  out.hunks = hunks.size();
  out.text = L"差异（" + std::to_wstring(out.hunks) + L" 处）：\n";
  const size_t shown = (std::min)(hunks.size(), size_t(4));
  for (size_t k = 0; k < shown; ++k) {
    out.text += L"  - 原：「" + Shorten(hunks[k].old_s, 36) + L"」 → + 「" +
                Shorten(hunks[k].new_s, 36) + L"」\n";
  }
  if (hunks.size() > shown)
    out.text += L"  …另有 " + std::to_wstring(hunks.size() - shown) + L" 处改动";
  return out;
}

}  // namespace autoime
