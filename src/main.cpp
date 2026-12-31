#include <Geode/Geode.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/ui/ColorPickPopup.hpp>
#include <Geode/utils/cocos.hpp>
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

// Цвета по порядку: основной, дополнительный, блоки, фон, земля
static char const* STYLE_NAMES[4] = {"Glow", "Neon", "Effect", "Material"};
static char const* COLOR_NAMES[5] = {"Main", "Accent", "Blocks", "BG", "Ground"};
static int const PRESETS[4][5][5] = {
    { // Glow
        {0xffffff, 0xff2d75, 0x000000, 0x0a0004, 0x000000},
        {0xffffff, 0x2d9bff, 0x000000, 0x00040c, 0x000000},
        {0xffffff, 0x3dff7a, 0x000000, 0x000a03, 0x000000},
        {0xffffff, 0xffa51f, 0x000000, 0x0c0500, 0x000000},
        {0xffffff, 0xa64bff, 0x000000, 0x06000c, 0x000000}},
    { // Neon
        {0xffffff, 0x8a2be2, 0x14002b, 0x12002a, 0x1b0038},
        {0x00fff0, 0xff00c8, 0x100020, 0x0a0018, 0x140028},
        {0x39ff14, 0x0b7a3b, 0x001a08, 0x001206, 0x00220c},
        {0xff3131, 0x8b0000, 0x1a0000, 0x120000, 0x240000},
        {0xfff200, 0xff7a00, 0x1f1200, 0x140b00, 0x261500}},
    { // Effect
        {0xffffff, 0xc8ff1e, 0x5e977f, 0x74b098, 0xffffff},
        {0xffffff, 0xffe14d, 0x4a6fb5, 0x6a93d9, 0xffffff},
        {0xffffff, 0xff8ad4, 0x8b5f9e, 0xab7cc0, 0xffffff},
        {0xffffff, 0x5dfdcb, 0xc26b5a, 0xe08a75, 0xffffff},
        {0x222222, 0xff5a5f, 0xd9d9d9, 0xf2f2f2, 0x222222}},
    { // Material
        {0xd8fff5, 0x52e0c4, 0x123c34, 0x071c18, 0x0d2e27},
        {0xe0f0ff, 0x4aa8ff, 0x10294a, 0x060f20, 0x0b1c36},
        {0xfff0d8, 0xd9a05b, 0x3d2914, 0x1c1208, 0x2e1f0f},
        {0xf0f0f0, 0x9aa0a6, 0x2b2f33, 0x141618, 0x202326},
        {0xffe0ea, 0xff5c8a, 0x3f1020, 0x1c060e, 0x2e0b17}},
};

static std::string colorKey(int style, int i) { return fmt::format("color-{}-{}", style, i); }

static ccColor3B styleColor(int style, int i) {
    int v = Mod::get()->getSavedValue<int>(colorKey(style, i), PRESETS[style][0][i]);
    return ccc3((v >> 16) & 255, (v >> 8) & 255, v & 255);
}

static void saveColor(int style, int i, ccColor3B c) {
    Mod::get()->setSavedValue<int>(colorKey(style, i), (c.r << 16) | (c.g << 8) | c.b);
}

static void setupColor(LevelEditorLayer* editor, int channel, ccColor3B color, bool blend) {
    auto action = editor->m_effectManager->getColorAction(channel);
    if (!action) return;
    action->m_color = color;
    action->m_fromColor = color;
    action->m_toColor = color;
    action->m_blending = blend;
}

enum Channel { MAIN = 900, ACCENT = 901, FILL = 902, HALO = 903 };

static GameObject* place(LevelEditorLayer* editor, int id, CCPoint pos, float sx, float sy,
                         float rot, int channel, int z, bool front = true) {
    auto o = editor->createObject(id, pos, true);
    if (!o) return nullptr;
    o->updateCustomScaleX(sx);
    o->updateCustomScaleY(sy);
    o->setRotation(rot);
    o->m_isNoTouch = true;
    o->m_editorLayer = DECO_LAYER;
    o->m_zLayer = front ? ZLayer::T1 : ZLayer::B2;
    o->m_zOrder = z;
    if (o->m_baseColor) o->m_baseColor->m_colorID = channel;
    if (o->m_detailColor) o->m_detailColor->m_colorID = channel;
    return o;
}

// Прямоугольник из залитого квадрата (30x30 = один блок)
static void box(LevelEditorLayer* editor, float x, float y, float w, float h,
                int channel, int z, float rot = 0.f, bool front = true) {
    int id = Mod::get()->getSettingValue<int64_t>("fill-id");
    place(editor, id, {x, y}, w / 30.f, h / 30.f, rot, channel, z, front);
}

static void decorateBlock(LevelEditorLayer* editor, int style, CCRect r) {
    float x = r.getMidX(), y = r.getMidY(), w = r.size.width, h = r.size.height;
    float m = std::min(w, h);
    float line = style == 2 ? 2.f : 1.5f; // толщина контура

    if (style < 2) box(editor, x, y, w + 8, h + 8, HALO, 0, 0.f, false);
    box(editor, x, y, w, h, FILL, 1);
    box(editor, x, y + h / 2 - line / 2, w, line, MAIN, 4);
    box(editor, x, y - h / 2 + line / 2, w, line, MAIN, 4);
    box(editor, x - w / 2 + line / 2, y, line, h, MAIN, 4);
    box(editor, x + w / 2 - line / 2, y, line, h, MAIN, 4);

    if (style == 0) // Glow: светлая верхняя грань
        box(editor, x, y + h / 2 - 3, w, 5, MAIN, 3);
    if (style == 1) // Neon: диагональные полосы
        for (float off : {-7.f, 0.f, 7.f})
            box(editor, x + off, y - off, m * 0.8f - std::abs(off), 2.5f, ACCENT, 2, -45.f);
    if (style == 2) // Effect: внутренняя рамка-точка
        box(editor, x, y, m * 0.2f, m * 0.2f, ACCENT, 2, 45.f);
    if (style == 3) { // Material: панель и блик
        box(editor, x, y, w * 0.65f, h * 0.65f, ACCENT, 2);
        box(editor, x, y, w * 0.45f, h * 0.45f, FILL, 3);
        box(editor, x, y, m * 0.9f, 3.f, MAIN, 5, -45.f);
    }
}

// Шипы, пилы и склоны: контур из копий самого объекта
static void decorateShape(LevelEditorLayer* editor, int style, GameObject* src) {
    auto copy = [&](float k, int channel, int z, bool front) {
        auto o = place(editor, src->m_objectID, src->getPosition(), src->m_scaleX * k,
                       src->m_scaleY * k, src->getRotation(), channel, z, front);
        if (o) {
            o->setFlipX(src->isFlipX());
            o->setFlipY(src->isFlipY());
        }
    };
    if (style < 2) copy(1.3f, HALO, 0, false);
    copy(1.05f, MAIN, 4, true);
    copy(0.75f, style == 3 ? ACCENT : FILL, 5, true);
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

static void decorate(int style) {
    auto editor = LevelEditorLayer::get();
    if (!editor) return;
    removeDeco(editor);

    auto main = styleColor(style, 0), accent = styleColor(style, 1);
    auto glow = style == 0 ? accent : (style == 1 ? accent : main);
    setupColor(editor, MAIN, main, false);
    setupColor(editor, ACCENT, accent, false);
    setupColor(editor, FILL, styleColor(style, 2), false);
    setupColor(editor, HALO, ccc3(glow.r * 2 / 3, glow.g * 2 / 3, glow.b * 2 / 3), true);
    setupColor(editor, 1000, styleColor(style, 3), false); // фон
    setupColor(editor, 1001, styleColor(style, 4), false); // земля

    std::vector<std::pair<GameObject*, Kind>> targets;
    for (auto obj : CCArrayExt<GameObject*>(editor->m_objects)) {
        auto kind = classify(obj);
        if (kind != Kind::Other && !obj->m_isNoTouch) targets.push_back({obj, kind});
    }
    for (auto [src, kind] : targets) {
        if (kind == Kind::Block || kind == Kind::Slab)
            decorateBlock(editor, style, src->getObjectRect());
        else decorateShape(editor, style, src);
    }
    Notification::create(
        fmt::format("{}: {} objects", STYLE_NAMES[style], targets.size()),
        NotificationIcon::Success
    )->show();
}

static CCMenuItemSpriteExtra* addButton(CCMenu* menu, CCNode* sprite, CCPoint pos,
                                        Function<void()> action) {
    auto btn = CCMenuItemExt::createSpriteExtra(
        sprite, [action = std::move(action)](auto) mutable { action(); });
    menu->addChildAtPosition(btn, Anchor::BottomLeft, pos);
    return btn;
}

class StylePopup : public Popup {
protected:
    int m_style = 0;
    ColorChannelSprite* m_swatches[5] = {};

    bool init(int style) {
        if (!Popup::init(360.f, 240.f)) return false;
        m_style = style;
        this->setTitle(STYLE_NAMES[style]);

        for (int p = 0; p < 5; ++p) {
            auto label = fmt::format("{}", p + 1);
            auto sprite = ButtonSprite::create(label.c_str());
            int tint = PRESETS[style][p][style < 2 ? 1 : 2];
            sprite->setColor(ccc3((tint >> 16) & 255, (tint >> 8) & 255, tint & 255));
            addButton(m_buttonMenu, sprite, {80.f + p * 50.f, 175.f}, [this, p] {
                for (int i = 0; i < 5; ++i) {
                    int v = PRESETS[m_style][p][i];
                    Mod::get()->setSavedValue<int>(colorKey(m_style, i), v);
                    m_swatches[i]->setColor(styleColor(m_style, i));
                }
            });
        }
        for (int i = 0; i < 5; ++i) {
            float x = 60.f + i * 60.f;
            m_swatches[i] = ColorChannelSprite::create();
            m_swatches[i]->setColor(styleColor(style, i));
            addButton(m_buttonMenu, m_swatches[i], {x, 120.f}, [this, i] {
                auto picker = ColorPickPopup::create(styleColor(m_style, i));
                picker->setCallback([self = Ref(this), i](ccColor4B const& c) {
                    saveColor(self->m_style, i, ccc3(c.r, c.g, c.b));
                    self->m_swatches[i]->setColor(ccc3(c.r, c.g, c.b));
                });
                picker->show();
            });
            auto name = CCLabelBMFont::create(COLOR_NAMES[i], "bigFont.fnt");
            name->setScale(0.35f);
            m_mainLayer->addChildAtPosition(name, Anchor::BottomLeft, {x, 90.f});
        }
        addButton(m_buttonMenu, ButtonSprite::create("Apply"), {180.f, 40.f}, [this] {
            decorate(m_style);
            this->onClose(nullptr);
        });
        return true;
    }

public:
    static StylePopup* create(int style) {
        auto ret = new StylePopup();
        if (ret->init(style)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

class DecoPopup : public Popup {
protected:
    bool init() {
        if (!Popup::init(240.f, 240.f)) return false;
        this->setTitle("Auto Deco");
        this->setID("deco-popup"_spr);
        for (int i = 0; i < 4; ++i) {
            addButton(m_buttonMenu, ButtonSprite::create(STYLE_NAMES[i]),
                      {120.f, 185.f - i * 37.f}, [this, i] {
                this->onClose(nullptr);
                StylePopup::create(i)->show();
            });
        }
        addButton(m_buttonMenu, ButtonSprite::create("Remove deco"), {120.f, 37.f}, [this] {
            if (auto editor = LevelEditorLayer::get()) removeDeco(editor);
            this->onClose(nullptr);
        });
        return true;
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
