#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <algorithm>
#include <map>
#include <typeinfo>

using namespace geode::prelude;

// World-space bounds of what is actually visible inside a node
static void collect(CCNode* node, CCRect& out, bool& found) {
    if (!node->isVisible()) return;
    bool leaf = node->getChildrenCount() == 0 || typeinfo_cast<CCMenuItem*>(node);
    if (!leaf) {
        for (auto child : CCArrayExt<CCNode*>(node->getChildren())) collect(child, out, found);
        return;
    }
    auto size = node->getContentSize();
    if (size.width <= 0 || size.height <= 0) return;
    auto a = node->convertToWorldSpace({0, 0});
    auto b = node->convertToWorldSpace({size.width, size.height});
    float x1 = std::min(a.x, b.x), x2 = std::max(a.x, b.x);
    float y1 = std::min(a.y, b.y), y2 = std::max(a.y, b.y);
    if (found) {
        x1 = std::min(x1, out.getMinX()); x2 = std::max(x2, out.getMaxX());
        y1 = std::min(y1, out.getMinY()); y2 = std::max(y2, out.getMaxY());
    }
    out = CCRect(x1, y1, x2 - x1, y2 - y1);
    found = true;
}

struct Base { CCPoint pos; float scale; };

class LayoutOverlay : public CCLayer {
    CCNode* m_ui = nullptr;
    CCNode* m_selected = nullptr;
    CCPoint m_last;
    std::map<CCNode*, Base> m_base;
    std::map<CCNode*, std::string> m_keys;
    std::vector<CCNode*> m_tools;
    CCDrawNode* m_frame = nullptr;
    CCDrawNode* m_bars = nullptr;
    std::map<CCNode*, float> m_alpha;
    std::map<CCNode*, std::pair<Ref<CCNode>, GLubyte>> m_opacity;
    int m_drag = -1; // 0 = move, 1 = size, 2 = opacity

public:
    static std::string keyFor(CCNode* ui, CCNode* node) {
        if (!node->getID().empty()) return std::string(node->getID());
        int n = 0;
        for (auto child : CCArrayExt<CCNode*>(ui->getChildren())) {
            if (child == node) break;
            if (typeid(*child) == typeid(*node)) n++;
        }
        return std::string(typeid(*node).name()) + "#" + std::to_string(n);
    }

    // Two separate layouts: "New" and "Old"
    static bool isOld() { return Mod::get()->getSavedValue<bool>("old", false); }
    static char const* slot() { return isOld() ? "layout-old" : "layout"; }

    static matjson::Value load() {
        return Mod::get()->getSavedValue<matjson::Value>(slot(), matjson::Value::object());
    }

    void switchLayout() {
        for (auto& [node, base] : m_base) {
            node->setPosition(base.pos);
            node->setScale(base.scale);
            this->fade(node, 1.f);
        }
        m_base.clear();
        m_keys.clear();
        m_alpha.clear();
        m_selected = nullptr;
        Mod::get()->setSavedValue("old", !isOld());
        this->apply();
    }

    // Fades every part of a group, relative to its original opacity
    void fade(CCNode* node, float alpha) {
        if (auto rgba = typeinfo_cast<CCRGBAProtocol*>(node)) {
            if (!m_opacity.count(node)) m_opacity[node] = {node, rgba->getOpacity()};
            rgba->setCascadeOpacityEnabled(false);
            rgba->setOpacity(static_cast<GLubyte>(m_opacity[node].second * alpha));
        }
        for (auto child : CCArrayExt<CCNode*>(node->getChildren())) fade(child, alpha);
    }

    float sliderX() { return CCDirector::get()->getWinSize().width / 2 - 70; }
    float sliderY(int i) { return CCDirector::get()->getWinSize().height - 85 - i * 25; }

    float factor(int i) {
        if (!m_selected) return 1.f;
        if (i == 1) return m_alpha[m_selected];
        float base = m_base[m_selected].scale;
        return base != 0 ? m_selected->getScale() / base : 1.f;
    }

    void drawBars() {
        m_bars->clear();
        for (int i = 0; i < 2; i++) {
            float min = i == 0 ? .5f : .1f, max = i == 0 ? 2.f : 1.f;
            float t = std::clamp((factor(i) - min) / (max - min), 0.f, 1.f);
            float x = sliderX(), y = sliderY(i);
            m_bars->drawSegment({x, y}, {x + 140, y}, 3, {.3f, .3f, .3f, 1});
            m_bars->drawDot({x + 140 * t, y}, 9, {0, 1, 0, 1});
        }
    }

    void slide(float touchX) {
        if (!m_selected) return;
        float t = std::clamp((touchX - sliderX()) / 140.f, 0.f, 1.f);
        if (m_drag == 1) {
            m_selected->setScale(m_base[m_selected].scale * (.5f + 1.5f * t));
        } else {
            m_alpha[m_selected] = .1f + .9f * t;
            fade(m_selected, m_alpha[m_selected]);
        }
        drawFrame();
        drawBars();
    }

    // Remembers the default place of every node, then applies the saved changes
    void apply() {
        auto data = load();
        for (auto node : CCArrayExt<CCNode*>(m_ui->getChildren())) {
            if (node == this || m_base.count(node)) continue;
            auto key = keyFor(m_ui, node);
            m_base[node] = {node->getPosition(), node->getScale()};
            m_keys[node] = key;
            m_alpha[node] = 1.f;
            if (!data.contains(key)) continue;
            float x = data[key]["x"].asDouble().unwrapOr(0);
            float y = data[key]["y"].asDouble().unwrapOr(0);
            float s = data[key]["s"].asDouble().unwrapOr(1);
            node->setPosition(m_base[node].pos + ccp(x, y));
            node->setScale(m_base[node].scale * s);
            m_alpha[node] = data[key]["o"].asDouble().unwrapOr(1);
            fade(node, m_alpha[node]);
        }
    }

    void save(CCNode* node) {
        auto data = load();
        auto base = m_base[node];
        auto value = matjson::Value::object();
        value["x"] = node->getPositionX() - base.pos.x;
        value["y"] = node->getPositionY() - base.pos.y;
        value["s"] = base.scale != 0 ? node->getScale() / base.scale : 1.f;
        value["o"] = m_alpha[node];
        data[m_keys[node]] = value;
        Mod::get()->setSavedValue(slot(), data);
    }

    void open() {
        this->apply();  // picks up buttons that other mods added later
        this->setVisible(true);
        for (auto& [node, alpha] : m_alpha) {
            if (alpha < 1.f) this->fade(node, alpha);
        }
        this->drawBars();
        this->setTouchEnabled(true);
    }

    static LayoutOverlay* create(CCNode* ui) {
        auto ret = new LayoutOverlay();
        if (ret->setup(ui)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    bool setup(CCNode* ui) {
        if (!CCLayer::init()) return false;
        m_ui = ui;
        auto win = CCDirector::get()->getWinSize();
        this->addChild(CCLayerColor::create({0, 0, 0, 60}));
        m_frame = CCDrawNode::create();
        this->addChild(m_frame);
        m_bars = CCDrawNode::create();
        this->addChild(m_bars);
        char const* labels[] = {"Size", "Opacity"};
        for (int i = 0; i < 2; i++) {
            auto label = CCLabelBMFont::create(labels[i], "bigFont.fnt");
            label->setScale(.35f);
            label->setPosition({sliderX() - 40, sliderY(i)});
            this->addChild(label);
        }
        char const* names[] = {"Reset", "Done"};
        for (int i = 0; i < 2; i++) {
            auto button = ButtonSprite::create(names[i]);
            button->setScale(.7f);
            button->setPosition({win.width / 2 + (i - .5f) * 80, win.height - 55});
            this->addChild(button);
            m_tools.push_back(button);
        }
        this->setVisible(false);
        return true;
    }

    void registerWithTouchDispatcher() override {
        CCDirector::get()->getTouchDispatcher()->addTargetedDelegate(this, -1000, true);
    }

    void drawFrame() {
        m_frame->clear();
        CCRect r;
        bool found = false;
        if (m_selected) collect(m_selected, r, found);
        if (!found) return;
        CCPoint v[4] = {
            {r.getMinX(), r.getMinY()}, {r.getMaxX(), r.getMinY()},
            {r.getMaxX(), r.getMaxY()}, {r.getMinX(), r.getMaxY()}
        };
        m_frame->drawPolygon(v, 4, {0, 0, 0, 0}, 1.f, {0, 1, 0, 1});
    }

    void tool(int i) {
        if (i == 1) {
            m_selected = nullptr;
            this->drawFrame();
            this->setTouchEnabled(false);
            this->setVisible(false);
            return;
        }
        // With a selection resets it, without one resets everything
        auto data = load();
        for (auto& [node, base] : m_base) {
            if (m_selected && node != m_selected) continue;
            node->setPosition(base.pos);
            node->setScale(base.scale);
            m_alpha[node] = 1.f;
            fade(node, 1.f);
            data.erase(m_keys[node]);
        }
        if (!m_selected) data = matjson::Value::object();
        Mod::get()->setSavedValue(slot(), data);
        this->drawFrame();
        this->drawBars();
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        auto point = touch->getLocation();
        m_drag = -1;
        for (int i = 0; i < 2; i++) {
            if (m_tools[i]->boundingBox().containsPoint(point)) {
                this->tool(i);
                return true;
            }
        }
        for (int i = 0; i < 2; i++) {
            if (std::abs(point.y - sliderY(i)) < 12 &&
                point.x > sliderX() - 10 && point.x < sliderX() + 150) {
                m_drag = i + 1;
                this->slide(point.x);
                return true;
            }
        }
        m_drag = 0;
        auto win = CCDirector::get()->getWinSize();
        float best = win.width * win.height * .6f;
        m_selected = nullptr;
        // The smallest group under the finger wins
        for (auto& [node, base] : m_base) {
            CCRect r;
            bool found = false;
            collect(node, r, found);
            float area = r.size.width * r.size.height;
            if (found && r.containsPoint(point) && area < best) {
                best = area;
                m_selected = node;
            }
        }
        m_last = point;
        this->drawFrame();
        this->drawBars();
        return true;
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        if (!m_selected || m_drag < 0) return;
        auto point = touch->getLocation();
        if (m_drag > 0) {
            this->slide(point.x);
            return;
        }
        m_selected->setPosition(m_selected->getPosition() + (point - m_last));
        m_last = point;
        this->drawFrame();
    }

    void ccTouchEnded(CCTouch*, CCEvent*) override {
        if (m_selected && m_drag >= 0) this->save(m_selected);
    }
};

class $modify(LayoutEditorUI, EditorUI) {
    struct Fields { LayoutOverlay* overlay = nullptr; };

    static void onModify(auto& self) {
        // Run after other mods have added their buttons
        (void)self.setHookPriorityPost("EditorUI::init", Priority::Late);
    }

    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;
        auto win = CCDirector::get()->getWinSize();

        auto menu = CCMenu::create();
        menu->setID("menu"_spr);
        menu->setPosition({0, 0});
        auto sprite = ButtonSprite::create("UI");
        sprite->setScale(.5f);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(LayoutEditorUI::onLayout));
        button->setPosition({win.width / 2 - 110, win.height - 20});
        menu->addChild(button);

        auto oldSprite = ButtonSprite::create(LayoutOverlay::isOld() ? "Old" : "New");
        oldSprite->setScale(.5f);
        auto toggle = CCMenuItemSpriteExtra::create(
            oldSprite, this, menu_selector(LayoutEditorUI::onToggle));
        toggle->setPosition({win.width / 2 - 70, win.height - 20});
        menu->addChild(toggle);
        this->addChild(menu);

        auto overlay = LayoutOverlay::create(this);
        overlay->setID("overlay"_spr);
        this->addChild(overlay, 1000);
        m_fields->overlay = overlay;

        // One frame later, so late additions are caught too
        Loader::get()->queueInMainThread([ref = Ref(overlay)] {
            if (ref->getParent()) ref->apply();
        });
        return true;
    }

    void onToggle(CCObject* sender) {
        if (!m_fields->overlay) return;
        m_fields->overlay->switchLayout();
        auto sprite = static_cast<ButtonSprite*>(
            static_cast<CCMenuItemSpriteExtra*>(sender)->getNormalImage());
        sprite->setString(LayoutOverlay::isOld() ? "Old" : "New");
    }

    void onLayout(CCObject*) {
        if (m_fields->overlay) m_fields->overlay->open();
    }
};
