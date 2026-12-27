// The 3D car preview of the app's pages (car_preview3d.h).

#include "gt4r/app/car_preview3d.h"

#include "gt4r/app/app.h"
#include "gt4r/app/game_area.h"
#include "gt4r/app/menu_cars.h"
#include "gt4r/menu/faces_car.h"
#include "gt4r/menu/runtime.h"
#include "gt4r/script/vm.h"

#include <algorithm>

namespace gt4r {

namespace {

void set_property(menu::Widget& w, const std::string& name, const std::string& type, std::vector<std::string> values) {
    for (menu::Property& p : w.properties)
        if (p.name == name) {
            p.type = type, p.values = std::move(values), p.items.clear(), p.widgets.clear(), p.is_list = false;
            return;
        }
    w.properties.push_back(menu::Property{name, type, std::move(values), {}, {}, false});
}

} // namespace

CarPreview3D::CarPreview3D() = default;
CarPreview3D::~CarPreview3D() = default;

CarPreview3D::Slot& CarPreview3D::slot(size_t i) {
    if (i >= slots_.size()) slots_.resize(i + 1);
    Slot& s = slots_[i];
    if (!s.face) {
        s.face = std::make_shared<menu::LiveWidget>();
        menu::Widget& w = s.face->data;
        w.type = "CarFace";
        // A normal face (no car-selection stage backdrops over the page), no mirrored copy, framed
        // front three-quarter like the disc's own car pictures. The lights are the face defaults
        // (light 0 on) plus a fill from the other side.
        set_property(w, "action_type", "string", {"normal"});
        set_property(w, "mirror", "digit", {"0"});
        set_property(w, "view_angle", "digit", {"28"});
        set_property(w, "camera_trans", "", {"0", "1.35", "7.2"});
        set_property(w, "camera_rotate", "", {"-7", "0", "0"});
        set_property(w, "trans", "", {"0", "0", "0"});
        set_property(w, "rotate", "", {"0", "150", "0"});
        set_property(w, "l0_pos", "", {"-0.5", "1", "0.8", "0"});
        set_property(w, "l1_enable", "digit", {"1"});
        set_property(w, "l1_pos", "", {"0.8", "0.4", "0.6", "0"});
        // The motion object MenuCars would make, made here already placed and fully faded in: a new
        // car on the face would otherwise be placed again and fade in over 120 pictures, every scroll.
        std::shared_ptr<menu::CarModelObject> model = menu::make_car_model_object();
        model->m.cur_alpha = model->m.alpha = 1;
        model->m.alpha_step = 0;
        model->m.yaw = 150;
        s.face->extras["car_model"] = std::make_shared<script::Variable>(menu::object_value(model));
    }
    return s;
}

void CarPreview3D::point(Slot& s, const std::string& label, int paint) {
    const std::string key = label + "#" + std::to_string(paint);
    if (key == s.shown) return;
    s.shown = key;
    set_property(s.face->data, "car_code", "string", {label});
    set_property(s.face->data, "car_color", "digit", {std::to_string(std::max(paint, 0))});
    if (const auto it = s.face->extras.find("car_model"); it != s.face->extras.end())
        if (auto cell = std::dynamic_pointer_cast<script::Variable>(it->second))
            if (auto model = cell->value.as<menu::CarModelObject>()) model->m.placed_car = label;
}

// How far a page of the app goes past 640 units on a screen wider than 16:9 (its left edge is 0): a car's face lies there
// too, and MenuCars draws nothing outside its page.
static float page_beside() { return std::max(game_area::width() - 640.0f, 0.0f); }

bool CarPreview3D::draw(App& app, const std::string& label, int paint, const SDL_FRect& dst,
                        const std::vector<std::pair<std::string, int>>& neighbors) {
    std::vector<Card> cards{{label, paint, dst, false}};
    if (label.empty() || dst.w <= 0 || dst.h <= 0 || !app.gpu() || !app.db()) return false;
    if (!cars_) cars_ = std::make_unique<MenuCars>(app);
    Slot& s = slot(0);
    point(s, label, paint);
    ++frame_;
    cars_->set_beside(page_beside());
    cars_->begin_frame(frame_, frame_);
    const bool ready = cars_->preload(label, paint);
    for (const auto& [n_label, n_paint] : neighbors)
        if (n_label != label) (void)cars_->preload(n_label, n_paint);
    // The face's rectangle in the menus' 640 x 480 page for this panel of the app's 640 x 360 page:
    // MenuCars draws the whole page's picture (transparent round the car) at that scale, so the car
    // lands in `dst` and the rest composites away.
    const menu::Rect at{dst.x, dst.y * 480.0f / 360.0f, dst.w, dst.h * 480.0f / 360.0f};
    cars_->draw(*s.face, nullptr, "", at, dst, 1.0f);
    cars_->end_frame();
    return ready;
}

void CarPreview3D::draw_grid(App& app, std::vector<Card>& cards) {
    for (Card& c : cards) c.modeled = false;
    if (cards.empty() || !app.gpu() || !app.db()) return;
    if (!cars_) cars_ = std::make_unique<MenuCars>(app);
    ++frame_;
    cars_->set_beside(page_beside());
    cars_->begin_frame(frame_, frame_);
    for (size_t i = 0; i < cards.size(); ++i) {
        Card& c = cards[i];
        if (c.label.empty() || c.dst.w <= 0 || c.dst.h <= 0) continue;
        Slot& s = slot(i);
        point(s, c.label, c.paint);
        c.modeled = cars_->preload(c.label, c.paint);
        const menu::Rect at{c.dst.x, c.dst.y * 480.0f / 360.0f, c.dst.w, c.dst.h * 480.0f / 360.0f};
        cars_->draw(*s.face, nullptr, "", at, c.dst, 1.0f);
    }
    cars_->end_frame();
}

} // namespace gt4r
