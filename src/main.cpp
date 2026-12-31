#include <Geode/Geode.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>

using namespace geode::prelude;

// Декор кладётся на этот слой редактора, чтобы его можно было удалить
constexpr int DECO_LAYER = 99;
constexpr int MAIN_CH = 900;   // свечение / основной цвет
constexpr int ACCENT_CH = 901; // акцент

enum class Kind { Block, Slab, Slope, Spike, Saw, Other };

// Определение типа объекта по данным самой игры
static Kind classify(GameObject* o) {
    auto type = o->m_objectType;
    bool hazard = type == GameObjectType::Hazard || type == GameObjectType::AnimatedHazard;
    if (hazard) return o->m_objectRadius > 0.f ? Kind::Saw : Kind::Spike;
    if (type == GameObjectType::Slope) return Kind::Slope;
    if (type == GameObjectType::Solid)
        return o->getContentSize().height < 20.f ? Kind::Slab : Kind::Block;
    return Kind::Other; // порталы, орбы, триггеры не трогаем
}

struct Layer {
    float scale;
    int channel;
    bool front;
};

struct Style {
    char const* name;
    ccColor3B main, accent;
    bool blendMain;
    std::vector<Layer> solid, hazard;
};

// Шаблоны стилей: меняй цвета и слои под себя
static std::vector<Style> const STYLES = {
    {"Glow", {40, 120, 255}, {170, 220, 255}, true,
        {{1.3f, MAIN_CH, false}, {1.15f, MAIN_CH, false}},
        {{1.35f, MAIN_CH, false}}},
    {"Neon", {255, 0, 200}, {0, 255, 240}, true,
        {{1.15f, MAIN_CH, false}, {0.8f, ACCENT_CH, true}},
        {{1.2f, MAIN_CH, false}, {0.6f, ACCENT_CH, true}}},
    {"Effect", {255, 110, 0}, {255, 230, 80}, true,
        {{1.5f, MAIN_CH, false}, {0.4f, ACCENT_CH, true}},
        {{1.6f, MAIN_CH, false}, {1.25f, ACCENT_CH, false}}},
    {"Material", {95, 80, 70}, {150, 130, 110}, false,
        {{0.85f, MAIN_CH, true}, {0.55f, ACCENT_CH, true}},
        {{0.65f, ACCENT_CH, true}}},
};

static void setupColor(LevelEditorLayer* editor, int channel, ccColor3B color, bool blend) {
    auto action = editor->m_effectManager->getColorAction(channel);
    if (!action) return;
    action->m_color = color;
    action->m_fromColor = color;
    action->m_toColor = color;
    action->m_blending = blend;
}

static int removeDeco(LevelEditorLayer* editor) {
    std::vector<GameObject*> found;
    for (auto obj : CCArrayExt<GameObject*>(editor->m_objects)) {
        if (obj->m_editorLayer == DECO_LAYER && obj->m_isNoTouch) found.push_back(obj);
    }
    if (editor->m_editorUI) editor->m_editorUI->deselectAll();
    for (auto obj : found) editor->removeObject(obj, true);
    return found.size();
}

static void decorate(Style const& style) {
    auto editor = LevelEditorLayer::get();
    if (!editor) return;

    removeDeco(editor); // повторное применение не накапливает декор
    setupColor(editor, MAIN_CH, style.main, style.blendMain);
    setupColor(editor, ACCENT_CH, style.accent, false);

    std::vector<std::pair<GameObject*, Kind>> targets;
    for (auto obj : CCArrayExt<GameObject*>(editor->m_objects)) {
        auto kind = classify(obj);
        if (kind != Kind::Other && !obj->m_isNoTouch) targets.push_back({obj, kind});
    }

    for (auto [src, kind] : targets) {
        bool hazard = kind == Kind::Spike || kind == Kind::Saw;
        for (auto const& layer : hazard ? style.hazard : style.solid) {
            auto deco = editor->createObject(src->m_objectID, src->getPosition(), true);
            if (!deco) continue;
            deco->setRotation(src->getRotation());
            deco->setFlipX(src->isFlipX());
            deco->setFlipY(src->isFlipY());
            deco->updateCustomScaleX(src->m_scaleX * layer.scale);
            deco->updateCustomScaleY(src->m_scaleY * layer.scale);
            deco->m_isNoTouch = true; // декор не влияет на прохождение
            deco->m_editorLayer = DECO_LAYER;
            deco->m_zLayer = layer.front ? ZLayer::T1 : ZLayer::B2;
            if (deco->m_baseColor) deco->m_baseColor->m_colorID = layer.channel;
            if (deco->m_detailColor) deco->m_detailColor->m_colorID = layer.channel;
        }
    }

    Notification::create(
        fmt::format("{}: обработано объектов: {}", style.name, targets.size()),
        NotificationIcon::Success
    )->show();
}

class DecoPopup : public Popup {
protected:
    bool init() {
        if (!Popup::init(240.f, 240.f)) return false;
        this->setTitle("Auto Deco");
        this->setID("deco-popup"_spr);

        float y = 185.f;
        for (int i = 0; i <= static_cast<int>(STYLES.size()); ++i) {
            bool clear = i == static_cast<int>(STYLES.size());
            auto btn = CCMenuItemSpriteExtra::create(
                ButtonSprite::create(clear ? "Remove deco" : STYLES[i].name),
                this, menu_selector(DecoPopup::onButton)
            );
            btn->setTag(i);
            m_buttonMenu->addChildAtPosition(btn, Anchor::BottomLeft, {120.f, y});
            y -= 37.f;
        }
        return true;
    }

    void onButton(CCObject* sender) {
        int i = sender->getTag();
        if (i < static_cast<int>(STYLES.size())) decorate(STYLES[i]);
        else if (auto editor = LevelEditorLayer::get()) removeDeco(editor);
        this->onClose(nullptr);
    }

public:
    static DecoPopup* create() {
        auto ret = new DecoPopup();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

static void openMenu() {
    if (!LevelEditorLayer::get()) return;
    if (CCScene::get()->getChildByID("deco-popup"_spr)) return;
    DecoPopup::create()->show();
}

$execute {
    listenForKeybindSettingPresses("open-menu", [](Keybind const&, bool down, bool repeat, double) {
        if (down && !repeat) openMenu();
    });
}

// Кнопка в меню паузы редактора (для телефонов)
class $modify(DecoPauseLayer, EditorPauseLayer) {
    bool init(LevelEditorLayer* editor) {
        if (!EditorPauseLayer::init(editor)) return false;
        auto menu = CCMenu::create();
        auto btn = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Deco"), this, menu_selector(DecoPauseLayer::onDeco)
        );
        menu->addChild(btn);
        menu->setPosition({CCDirector::get()->getWinSize().width / 2, 25.f});
        this->addChild(menu, 10);
        return true;
    }
    void onDeco(CCObject*) { openMenu(); }
};
