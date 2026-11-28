#pragma once
// "I search <tmp> for ..." is both a core step (file_search.feature: the walk itself) and a step of the search window
// (search_window.feature). A UI scenario's earlier step sets `run`, and the core step hands the search to the window.
#include <functional>
#include <string>

#include "world.h"

namespace fileem::bdd {

struct SearchDispatch {
    std::function<void(World&, const std::string& pattern)> run;
};

}  // namespace fileem::bdd
