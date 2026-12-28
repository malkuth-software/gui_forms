// Gate class: an ID-keyed collection's selection survives a model that
// drops the selected ID.
//
// TreeView, TreeListView and ObjectView each select an item by its stable ID.
// A program that filters or refills one replaces the model under a selection
// it holds. The class covers every such control, in one sequence:
// - a model without the selected ID leaves nothing selected, and says so once
//   (selection_changed, from the dropped ID to none), as a user's change would;
// - a model that keeps the selected ID keeps the selection and says nothing;
// - selecting an ID the model does not hold is refused (a std::logic_error)
//   and changes nothing;
// - selecting one it holds selects it and says so once.
// Pocket Reference stopped at the fail-fast gate when it selected a row its
// own filter had left out (pocket_reference 8e99184). A program that mirrors
// the selection then needs the drop announced, so it never selects an ID the
// model lost.
//
// The negative control is the judge itself: a sequence with the drop
// unannounced, or with a refused selection that changed state, must be
// found.

#include <gui_forms/collection_controls.hpp>
#include <gui_forms/controls/object_view.hpp>
#include <gui_forms/controls/tree_list_view.hpp>
#include <gui_forms/controls/tree_view.hpp>
#include <gui_forms/window.hpp>

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace gui_forms;

// What one control did at each step of the sequence: the selection it reads
// after the step, and the changes it announced during it (each as
// "previous>current", none as "").
struct Step {
    std::string selected{};
    std::vector<std::string> announced{};
    bool refused{};
};

struct Observed {
    std::string control{};
    Step dropped{};    // a model without the selected "b"
    Step kept{};       // a model that keeps nothing selected, then no change
    Step absent{};     // selecting "b", which the model lacks
    Step selected{};   // selecting "c"
    Step kept_again{}; // a model that keeps "c"
};

std::string change_text(const std::string& previous, const std::string& current) {
    const std::string text = previous + ">" + current;
    return text;
}

// The findings for one control's sequence; none when it holds the class.
std::vector<std::string> judge(const Observed& observed) {
    std::vector<std::string> findings;
    const std::string& name = observed.control;
    if (!observed.dropped.selected.empty()) {
        findings.push_back(name + ": a model without \"b\" still selects \"" + observed.dropped.selected + "\"");
    }
    if (observed.dropped.announced.size() != 1U || observed.dropped.announced[0] != change_text("b", "")) {
        findings.push_back(name + ": a model without \"b\" announces " +
                           std::to_string(observed.dropped.announced.size()) +
                           " changes, not one from \"b\" to none");
    }
    if (!observed.kept.selected.empty() || !observed.kept.announced.empty()) {
        findings.push_back(name + ": a new model with nothing selected selects or announces something");
    }
    if (!observed.absent.refused) {
        findings.push_back(name + ": selecting an ID the model lacks is not refused");
    }
    if (!observed.absent.selected.empty() || !observed.absent.announced.empty()) {
        findings.push_back(name + ": a refused selection changed the selection or announced one");
    }
    if (observed.selected.selected != "c" || observed.selected.announced.size() != 1U ||
        observed.selected.announced[0] != change_text("", "c")) {
        findings.push_back(name + ": selecting \"c\" does not select it and announce it once");
    }
    if (observed.kept_again.selected != "c" || !observed.kept_again.announced.empty()) {
        findings.push_back(name + ": a model that keeps \"c\" loses it or announces a change");
    }
    return findings;
}

// Records the announcements of each control's selection_changed.
class Recorder final : public Component {
public:
    void tree(const TreeSelectionChange& change) {
        announced.push_back(change_text(change.previous_id, change.current_id));
    }
    void tree_list(const TreeListSelectionChange& change) {
        std::string previous{};
        if (change.previous_id.present()) {
            previous = (*change.previous_id.value()).to_std_string();
        }
        std::string current{};
        if (change.current_id.present()) {
            current = (*change.current_id.value()).to_std_string();
        }
        announced.push_back(change_text(previous, current));
    }
    void object(const ObjectSelectionChange& change) {
        announced.push_back(change_text(change.previous_id, change.current_id));
    }
    std::vector<std::string> take() {
        std::vector<std::string> taken = std::move(announced);
        announced.clear();
        return taken;
    }
    std::vector<std::string> announced{};
};

// --- TreeView -------------------------------------------------------------

std::vector<TreeViewItem> tree_items(const std::vector<std::string>& ids) {
    std::vector<TreeViewItem> items;
    for (const std::string& id : ids) {
        TreeViewItem item{};
        item.stable_id = id;
        item.text = id;
        items.push_back(item);
    }
    return items;
}

Step tree_step(TreeView& tree, Recorder& recorder) {
    Step step{};
    step.selected = tree.selected_id.read();
    step.announced = recorder.take();
    return step;
}

Observed observe_tree_view() {
    Observed observed{};
    observed.control = "TreeView";
    const std::shared_ptr<TreeView> tree = make_control<TreeView>(StableId("gate.collection.tree"));
    Window window(tree, Size{200.0, 200.0});
    Recorder recorder;
    on((*tree).selection_changed(), recorder, &Recorder::tree);
    (*tree).set_items(tree_items({"a", "b", "c"}));
    (*tree).selected_id = std::string("b");
    static_cast<void>(recorder.take());
    (*tree).set_items(tree_items({"a", "c"}));
    observed.dropped = tree_step(*tree, recorder);
    (*tree).set_items(tree_items({"a", "c", "d"}));
    observed.kept = tree_step(*tree, recorder);
    bool refused = false;
    try {
        (*tree).selected_id = std::string("b");
    } catch (const std::logic_error&) {
        refused = true;
    }
    observed.absent = tree_step(*tree, recorder);
    observed.absent.refused = refused;
    (*tree).selected_id = std::string("c");
    observed.selected = tree_step(*tree, recorder);
    (*tree).set_items(tree_items({"c", "e"}));
    observed.kept_again = tree_step(*tree, recorder);
    return observed;
}

// --- TreeListView ---------------------------------------------------------

std::vector<TreeListNode> tree_list_nodes(const std::vector<std::string>& ids) {
    std::vector<TreeListNode> nodes;
    for (const std::string& id : ids) {
        TreeListNode node{};
        node.stable_id = id;
        node.text = id;
        nodes.push_back(node);
    }
    return nodes;
}

Step tree_list_step(TreeListView& list, Recorder& recorder) {
    Step step{};
    const std::optional<std::string> selected = list.selected_id.read();
    step.selected = selected.has_value() ? *selected : std::string();
    step.announced = recorder.take();
    return step;
}

Observed observe_tree_list_view() {
    Observed observed{};
    observed.control = "TreeListView";
    const std::shared_ptr<TreeListView> list = make_control<TreeListView>(StableId("gate.collection.tree_list"));
    Window window(list, Size{200.0, 200.0});
    Recorder recorder;
    on((*list).selection_changed(), recorder, &Recorder::tree_list);
    std::vector<TreeListColumn> columns(1U);
    columns[0].stable_id = "name";
    columns[0].text = "Name";
    (*list).set_columns(std::move(columns));
    (*list).set_nodes(tree_list_nodes({"a", "b", "c"}));
    (*list).selected_id = std::optional<std::string>("b");
    static_cast<void>(recorder.take());
    (*list).set_nodes(tree_list_nodes({"a", "c"}));
    observed.dropped = tree_list_step(*list, recorder);
    (*list).set_nodes(tree_list_nodes({"a", "c", "d"}));
    observed.kept = tree_list_step(*list, recorder);
    bool refused = false;
    try {
        (*list).selected_id = std::optional<std::string>("b");
    } catch (const std::logic_error&) {
        refused = true;
    }
    observed.absent = tree_list_step(*list, recorder);
    observed.absent.refused = refused;
    (*list).selected_id = std::optional<std::string>("c");
    observed.selected = tree_list_step(*list, recorder);
    (*list).set_nodes(tree_list_nodes({"c", "e"}));
    observed.kept_again = tree_list_step(*list, recorder);
    return observed;
}

// --- ObjectView -----------------------------------------------------------

std::vector<ObjectViewItem> object_items(const std::vector<std::string>& ids) {
    std::vector<ObjectViewItem> items;
    for (const std::string& id : ids) {
        ObjectViewItem item{};
        item.stable_id = id;
        item.name = id;
        items.push_back(item);
    }
    return items;
}

Step object_step(ObjectView& view, Recorder& recorder) {
    Step step{};
    step.selected = view.selected_id.read();
    step.announced = recorder.take();
    return step;
}

Observed observe_object_view() {
    Observed observed{};
    observed.control = "ObjectView";
    const std::shared_ptr<ObjectView> view = make_control<ObjectView>(StableId("gate.collection.object"));
    Window window(view, Size{200.0, 200.0});
    Recorder recorder;
    on((*view).selection_changed(), recorder, &Recorder::object);
    (*view).set_items(object_items({"a", "b", "c"}));
    (*view).selected_id = std::string("b");
    static_cast<void>(recorder.take());
    (*view).set_items(object_items({"a", "c"}));
    observed.dropped = object_step(*view, recorder);
    (*view).set_items(object_items({"a", "c", "d"}));
    observed.kept = object_step(*view, recorder);
    bool refused = false;
    try {
        (*view).selected_id = std::string("b");
    } catch (const std::logic_error&) {
        refused = true;
    }
    observed.absent = object_step(*view, recorder);
    observed.absent.refused = refused;
    (*view).selected_id = std::string("c");
    observed.selected = object_step(*view, recorder);
    (*view).set_items(object_items({"c", "e"}));
    observed.kept_again = object_step(*view, recorder);
    return observed;
}

// The negative control: sequences that break the class, each found.
void test_the_judge_finds_a_broken_sequence() {
    Observed good{};
    good.control = "model";
    good.dropped.announced = {change_text("b", "")};
    good.absent.refused = true;
    good.selected.selected = "c";
    good.selected.announced = {change_text("", "c")};
    good.kept_again.selected = "c";
    if (!judge(good).empty()) {
        throw std::runtime_error("the judge refuses a sequence that holds the class: " + judge(good)[0]);
    }
    Observed silent = good;
    silent.dropped.announced.clear();
    Observed stale = good;
    stale.dropped.selected = "b";
    Observed changed = good;
    changed.absent.selected = "b";
    const Observed broken[] = {silent, stale, changed};
    for (const Observed& sequence : broken) {
        if (judge(sequence).empty()) {
            throw std::runtime_error("the negative control: the judge passes a sequence that breaks the class");
        }
    }
}

} // namespace

int main() {
    try {
        test_the_judge_finds_a_broken_sequence();
        const Observed observed[] = {observe_tree_view(), observe_tree_list_view(), observe_object_view()};
        std::vector<std::string> findings;
        for (const Observed& sequence : observed) {
            const std::vector<std::string> found = judge(sequence);
            findings.insert(findings.end(), found.begin(), found.end());
        }
        for (const std::string& finding : findings) {
            std::cerr << "collection_state_gate: " << finding << '\n';
        }
        if (!findings.empty()) {
            return EXIT_FAILURE;
        }
    } catch (const std::exception& error) {
        std::cerr << "collection_state_gate: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "collection_state_gate: passed\n";
    return EXIT_SUCCESS;
}
