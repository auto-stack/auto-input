// AutoIME - horizontal candidate geometry implementation (PLAN-078 T-06).
#include "candidate_layout.h"

#include <algorithm>

namespace {

int ScaleMetric(int value, unsigned dpi) {
  return MulDiv(value, static_cast<int>(dpi ? dpi : 96), 96);
}

int Clamp(int value, int lo, int hi) {
  if (value < lo) return lo;
  if (value > hi) return hi;
  return value;
}

}  // namespace

CandidateMetrics CandidateMetricsForDpi(unsigned dpi) {
  CandidateMetrics m;
  m.row_h = ScaleMetric(m.row_h, dpi);
  m.preedit_h = ScaleMetric(m.preedit_h, dpi);
  m.footer_h = ScaleMetric(m.footer_h, dpi);
  m.pad_x = ScaleMetric(m.pad_x, dpi);
  m.pad_y = ScaleMetric(m.pad_y, dpi);
  m.label_gap = ScaleMetric(m.label_gap, dpi);
  m.item_gap = ScaleMetric(m.item_gap, dpi);
  m.item_pad_x = ScaleMetric(m.item_pad_x, dpi);
  m.border = ScaleMetric(m.border, dpi);
  m.corner_radius = ScaleMetric(m.corner_radius, dpi);
  m.item_radius = ScaleMetric(m.item_radius, dpi);
  m.preedit_gap = ScaleMetric(m.preedit_gap, dpi);
  m.footer_gap = ScaleMetric(m.footer_gap, dpi);
  m.wrap_gap = ScaleMetric(m.wrap_gap, dpi);
  m.margin = ScaleMetric(m.margin, dpi);
  return m;
}

CandidateLayout ComputeCandidateLayout(const std::vector<SIZE>& item_sizes,
                                       int label_width, bool has_preedit,
                                       int preedit_width,
                                       const CandidateMetrics& m,
                                       int max_width, bool show_segment,
                                       bool show_forget, bool show_emoji) {
  CandidateLayout out;
  out.has_preedit = has_preedit;
  const int available = (std::max)(max_width, 1);
  const int content_left = (std::min)(m.border + m.pad_x, (available - 1) / 2);
  const int frame_x = content_left * 2;
  const int inner = available - frame_x;
  const int label_block = m.item_pad_x * 2 + (label_width > 0 ? label_width : 0) +
                          (label_width > 0 ? m.label_gap : 0);
  const int base_y = m.border + m.pad_y;

  // One width per item: padding + label block + measured text, clipped to the
  // usable width so an over-long term still gets a deterministic rectangle.
  std::vector<int> widths;
  widths.reserve(item_sizes.size());
  int min_item = label_block > 0 ? label_block : 1;
  if (min_item > inner) min_item = inner;
  for (const SIZE& size : item_sizes) {
    const int natural = label_block + (size.cx > 0 ? size.cx : 0);
    widths.push_back(Clamp(natural, min_item, inner));
  }

  // Greedy left-to-right rows. Order is display order, so a click index is the
  // engine page index.
  std::vector<int> row_widths;
  std::vector<size_t> row_start;  // first item of each row
  int row_w = 0;
  size_t row_first = 0;
  for (size_t i = 0; i < widths.size(); ++i) {
    const int gap = (i == row_first) ? 0 : m.item_gap;
    if (i != row_first && row_w + gap + widths[i] > inner) {
      row_widths.push_back(row_w);
      row_start.push_back(row_first);
      row_first = i;
      row_w = widths[i];
    } else {
      row_w += gap + widths[i];
    }
  }
  if (!widths.empty()) {
    row_widths.push_back(row_w);
    row_start.push_back(row_first);
  }

  int ped_min = m.item_pad_x * 2 + 1;
  if (ped_min > inner) ped_min = inner;
  const int ped_w =
      has_preedit
          ? Clamp(m.item_pad_x * 2 + (preedit_width > 0 ? preedit_width : 0),
                  ped_min, inner)
          : 0;
  int content_w = ped_w;
  for (int w : row_widths) {
    if (w > content_w) content_w = w;
  }
  if (content_w < 1) content_w = 1;

  out.width = content_w + frame_x;
  const int rows = static_cast<int>(row_widths.size());
  out.row_count = rows;
  const int preedit_block = has_preedit ? m.preedit_h + m.preedit_gap : 0;
  const int rows_height = rows * m.row_h + (std::max)(rows - 1, 0) * m.wrap_gap;
  out.height = base_y * 2 + preedit_block + rows_height;

  if (has_preedit) {
    out.preedit.left = content_left;
    out.preedit.top = base_y;
    out.preedit.right = content_left + content_w;
    out.preedit.bottom = base_y + m.preedit_h;
  }

  const int rows_top = base_y + preedit_block;
  const int controls = static_cast<int>(show_segment) +
                       static_cast<int>(show_forget) + static_cast<int>(show_emoji);
  const int tool_pad = (std::min)(m.pad_y, (available - 1) / 2);
  const int tool_w = (std::min)(m.footer_h, available - tool_pad * 2);
  const int per_row = (std::max)(1, (available - tool_pad * 2) / tool_w);
  out.card = {0, 0, out.width, out.height};
  if (controls) {
    const int columns = (std::min)(per_row, controls);
    const int toolbar_w = columns * tool_w + tool_pad * 2;
    const int toolbar_h = ((controls + columns - 1) / columns) * m.footer_h + tool_pad * 2;
    out.width = (std::max)(out.width, toolbar_w);
    OffsetRect(&out.card, out.width - out.card.right, 0);
    const int toolbar_y = out.height + m.footer_gap;
    out.toolbar = {out.width - toolbar_w, toolbar_y, out.width, toolbar_y + toolbar_h};
    int index = 0;
    auto place = [&](bool show, RECT* button) {
      if (!show) return;
      const int col = index % columns;
      const int remaining = (std::min)(columns, controls - index + col);
      const int x = out.toolbar.right - tool_pad - (remaining - col) * tool_w;
      const int y = toolbar_y + tool_pad + (index / columns) * m.footer_h;
      *button = {x, y, x + tool_w, y + m.footer_h};
      ++index;
    };
    place(show_segment, &out.segment_button);
    place(show_forget, &out.forget_button);
    place(show_emoji, &out.emoji_button);
    out.height = out.toolbar.bottom;
  }
  if (has_preedit) OffsetRect(&out.preedit, out.card.left, 0);
  out.items.resize(widths.size());
  for (int r = 0; r < rows; ++r) {
    const int y = rows_top + r * (m.row_h + m.wrap_gap);
    int x = content_left + out.card.left;
    const size_t first = row_start[static_cast<size_t>(r)];
    const size_t count =
        (static_cast<size_t>(r) + 1 < row_start.size())
            ? row_start[static_cast<size_t>(r) + 1] - first
            : widths.size() - first;
    for (size_t k = 0; k < count; ++k) {
      const size_t i = first + k;
      RECT rect = {x, y, x + widths[i], y + m.row_h};
      out.items[i] = rect;
      x += widths[i] + m.item_gap;
    }
  }
  return out;
}

int HitTestCandidate(const CandidateLayout& layout, POINT pt) {
  for (size_t i = 0; i < layout.items.size(); ++i) {
    const RECT& rect = layout.items[i];
    if (pt.x >= rect.left && pt.x < rect.right && pt.y >= rect.top &&
        pt.y < rect.bottom) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

int CandidateDigitIndex(int keysym, size_t candidate_count) {
  if (keysym < '1' || keysym > '9') return -1;
  const int index = keysym - '1';
  if (index >= static_cast<int>(candidate_count)) return -1;
  return index;
}

bool AcceptCandidateClick(uint64_t click_version, uint64_t current_version,
                          int page_index, size_t candidate_count) {
  if (click_version == 0 || click_version != current_version) return false;
  if (page_index < 0) return false;
  return static_cast<size_t>(page_index) < candidate_count;
}
