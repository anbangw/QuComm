#pragma once
#include "simulation/viewer/controls.hpp"
#include "simulation/viewer/document.hpp"
#include "simulation/viewer/render.hpp"
#include "simulation/viewer/state.hpp"
#include "simulation/viewer/styles.hpp"
#include <array>

namespace dqc::detail {
// The assets form one self-contained document and one JavaScript closure.
// Keep their order here; exporting never needs files, a server, or a JS build.
inline constexpr std::array cycle_viewer_head{viewer::document_head, viewer::styles, viewer::document_body};
inline constexpr std::array cycle_viewer_tail{viewer::state, viewer::render, viewer::controls};
} // namespace dqc::detail
