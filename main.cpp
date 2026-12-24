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

    static matjson::Value load() {
        return Mod::get()->getSavedValue<matjson::Value>("layout", matjson::Value::object());
    }

    // Remembers the default place of every node, then applies the saved changes
    void apply() {
        auto data = load();
        for (auto node : CCArrayExt<CCNode*>(m_ui->getChildren())) {
            if (node == this || m_base.count(node)) continue;
            auto key = keyFor(m_ui, node);
            m_base[node] = {node->getPosition(), node->getScale()};
            m_keys[node] = key;
            if (!data.contains(key)) continue;
            float x = data[key]["x"].asDouble().unwrapOr(0);
            float y = data[key]["y"].asDouble().unwrapOr(0);
            float s = data[key]["s"].asDouble().unwrapOr(1);
            node->setPosition(m_base[node].pos + ccp(x, y));
            node->setScale(m_base[node].scale * s);
        }
    }

    void save(CCNode* node) {
        auto data = load();
        auto base = m_base[node];
        auto value = matjson::Value::object();
        value["x"] = node->getPositionX() - base.pos.x;
        value["y"] = node->getPositionY() - base.pos.y;
        value["s"] = base.scale != 0 ? node->getScale() / base.scale : 1.f;
        data[m_keys[node]] = value;
        Mod::get()->setSavedValue("layout", data);
    }

    void open() {
        this->apply();  // picks up buttons that other mods added later
        this->setVisible(true);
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
        char const* names[] = {"-", "+", "Reset", "Done"};
        for (int i = 0; i < 4; i++) {
            auto button = ButtonSprite::create(names[i]);
            button->setScale(.7f);
            button->setPosition({win.width / 2 + (i - 1.5f) * 60, win.height - 55});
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
        if (i == 3) {
            m_selected = nullptr;
            this->drawFrame();
            this->setTouchEnabled(false);
            this->setVisible(false);
            return;
        }
        if (i == 2) {
            // With a selection resets it, without one resets everything
            auto data = load();
            for (auto& [node, base] : m_base) {
                if (m_selected && node != m_selected) continue;
                node->setPosition(base.pos);
                node->setScale(base.scale);
                data.erase(m_keys[node]);
            }
            if (!m_selected) data = matjson::Value::object();
            Mod::get()->setSavedValue("layout", data);
        }
        else if (m_selected) {
            m_selected->setScale(m_selected->getScale() * (i == 0 ? .9f : 1.1f));
            this->save(m_selected);
        }
        this->drawFrame();
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        auto point = touch->getLocation();
        for (int i = 0; i < 4; i++) {
            if (m_tools[i]->boundingBox().containsPoint(point)) {
                this->tool(i);
                return true;
            }
        }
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
        return true;
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        if (!m_selected) return;
        auto point = touch->getLocation();
        m_selected->setPosition(m_selected->getPosition() + (point - m_last));
        m_last = point;
        this->drawFrame();
    }

    void ccTouchEnded(CCTouch*, CCEvent*) override {
        if (m_selected) this->save(m_selected);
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

    void onLayout(CCObject*) {
        if (m_fields->overlay) m_fields->overlay->open();
    }
};
