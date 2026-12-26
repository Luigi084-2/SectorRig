// SPDX-License-Identifier: GPL-3.0-or-later
#include "HomeView.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOffscreenSurface>
#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <cmath>
#include <memory>

namespace {

constexpr float kFloor = -1.16f;

double wrap(double d) { return d - kPlaces * std::floor(d / kPlaces + .5); }

const char* kVertex = R"(
attribute highp vec3 aPos;
attribute highp vec3 aNormal;
attribute mediump vec3 aColor;
attribute mediump float aGloss;
attribute mediump vec2 aUv;
uniform highp mat4 uModel;
uniform highp mat4 uCamera;
uniform highp float uMirror;
varying highp vec3 vPos;
varying highp vec3 vNormal;
varying mediump vec3 vColor;
varying mediump float vGloss;
varying mediump vec2 vUv;
void main() {
    vec4 p = uModel * vec4(aPos, 1.0);
    vNormal = (uModel * vec4(aNormal, 0.0)).xyz;
    vPos = p.xyz;
    if (uMirror > 0.5) p.y = 2.0 * float(FLOOR) - p.y;
    vColor = aColor;
    vGloss = aGloss;
    vUv = aUv;
    gl_Position = uCamera * p;
}
)";
// shade(): kept the same as models::shade.
const char* kFragment = R"(
varying highp vec3 vPos;
varying highp vec3 vNormal;
varying mediump vec3 vColor;
varying mediump float vGloss;
varying mediump vec2 vUv;
uniform highp vec3 uEye;
uniform highp float uMirror;
uniform mediump float uLight;
uniform mediump float uFace;
uniform highp float uHeight;
uniform mediump vec3 uGlow;
uniform sampler2D uTexture;
highp float softbox(highp vec3 r) {
    highp float e = 0.10 + 0.28 * smoothstep(-0.3, 0.9, r.y);
    e += 1.9 * smoothstep(0.55, 0.72, r.y) * smoothstep(-0.75, -0.45, r.x) * (1.0 - smoothstep(0.45, 0.75, r.x)) * smoothstep(0.0, 0.2, r.z);
    e += 1.1 * smoothstep(0.62, 0.74, -r.x) * (1.0 - smoothstep(0.84, 0.93, -r.x)) * smoothstep(-0.6, -0.3, r.y);
    e += 0.5 * smoothstep(0.7, 0.85, r.x) * smoothstep(-0.4, 0.1, r.y);
    return e;
}
mediump vec3 backdrop() {
    highp float y = gl_FragCoord.y / uHeight;
    return mix(vec3(0.035, 0.040, 0.052), vec3(0.105, 0.115, 0.145), smoothstep(0.0, 0.75, y)) + uGlow * 0.10 * smoothstep(0.55, 0.0, abs(y - 0.42));
}
void main() {
    highp vec3 v = normalize(uEye - vPos);
    highp vec3 n = normalize(vNormal);
    if (dot(n, v) < 0.0) n = -n;
    mediump vec3 c = pow(vColor, vec3(2.2));
    if (uFace > 0.5) c = pow(texture2D(uTexture, vUv).rgb, vec3(2.2));
    highp vec3 r = reflect(-v, n);
    highp vec3 key = vec3(-0.38, 0.62, 0.68);
    mediump float metal = clamp(vGloss - 1.0, 0.0, 1.0);
    mediump float varnish = min(vGloss, 1.0);
    highp float fresnel = 0.05 + 0.95 * pow(1.0 - max(0.0, dot(n, v)), 5.0);
    highp float env = softbox(r);
    highp vec3 o;
    if (uFace > 0.5) o = c * 1.0 + vec3(env * fresnel * 0.55);
    else {
        o = c * ((0.22 + 0.1 * n.y + 1.15 * max(0.0, dot(n, key)) + 0.3 * max(0.0, dot(n, vec3(0.75, 0.05, 0.5)))) * (1.0 - 0.85 * metal));
        o += vec3(env * fresnel * varnish * (1.0 - metal) + varnish * (1.0 - metal) * 0.35 * pow(max(0.0, dot(r, key)), 40.0));
        o += c * (env * metal * 1.15);
        o *= 1.12;
        o = clamp(o * (2.51 * o + 0.03) / (o * (2.43 * o + 0.59) + 0.14), 0.0, 1.0);
    }
    mediump vec3 screen = pow(clamp(o, 0.0, 1.0), vec3(1.0 / 2.2));
    mediump float seen = uLight;
    if (uMirror > 0.5) seen *= 0.30 * (1.0 - smoothstep(0.0, 0.95, vPos.y - float(FLOOR)));
    gl_FragColor = vec4(mix(backdrop(), screen, seen), 1.0);
}
)";
const char* kBackVertex = "attribute highp vec3 aPos;\nvoid main() { gl_Position = vec4(aPos.xy, 0.0, 1.0); }\n";

class GlCanvas : public QOpenGLWidget, protected QOpenGLFunctions {
public:
    explicit GlCanvas(HomeView* home) : QOpenGLWidget(home), m_home(home) {
        QSurfaceFormat f;
        f.setSamples(4);
        f.setDepthBufferSize(24);
        setFormat(f);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    ~GlCanvas() override { free(); }
    void newFaces() { m_facesOld = true; }

private:
    struct Part { QOpenGLBuffer buffer{QOpenGLBuffer::VertexBuffer}; int count = 0; };
    void free() {
        if (!context()) return;
        makeCurrent();
        for (auto& t : m_faces) t.reset();
        for (auto& p : m_parts) p.buffer.destroy();
        m_program.reset();
        m_back.reset();
        doneCurrent();
    }
    void load(Part& p, const models::Mesh& m) {
        p.buffer.create();
        p.buffer.bind();
        p.buffer.allocate(m.data(), static_cast<int>(m.size() * sizeof(models::Vertex)));
        p.count = static_cast<int>(m.size());
        p.buffer.release();
    }
    void initializeGL() override {
        connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] { free(); }, Qt::UniqueConnection);
        initializeOpenGLFunctions();
        const QByteArray floor = "#define FLOOR " + QByteArray::number(kFloor, 'f', 3) + "\n";
        m_program = std::make_unique<QOpenGLShaderProgram>();
        m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, floor + kVertex);
        m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, floor + kFragment);
        const char* names[] = {"aPos", "aNormal", "aColor", "aGloss", "aUv"};
        for (int i = 0; i < 5; ++i) m_program->bindAttributeLocation(names[i], i);
        m_back = std::make_unique<QOpenGLShaderProgram>();
        m_back->addShaderFromSourceCode(QOpenGLShader::Vertex, kBackVertex);
        const QByteArray all(kFragment);   // the backdrop alone: the same function
        const auto from = all.indexOf("mediump vec3 backdrop()"), to = all.indexOf("void main()");
        m_back->addShaderFromSourceCode(QOpenGLShader::Fragment, "uniform highp float uHeight;\nuniform mediump vec3 uGlow;\n" + all.mid(from, to - from) + "void main() { gl_FragColor = vec4(backdrop(), 1.0); }\n");
        m_back->bindAttributeLocation("aPos", 0);
        if (!m_program->link() || !m_back->link()) qWarning("SectorRig: shaders: %s %s", qPrintable(m_program->log()), qPrintable(m_back->log()));
        for (int i = 0; i < kPlaces; ++i) load(m_parts[static_cast<size_t>(i)], models::instrument(static_cast<Place>(i)));
        load(m_parts[kPlaces], models::card(HomeView::kW, HomeView::kH, .07f));
        load(m_parts[kPlaces + 1], models::cardFace(HomeView::kW, HomeView::kH, .003f));
        models::Mesh screen(3);
        screen[0].x = -1; screen[0].y = -1; screen[1].x = 3; screen[1].y = -1; screen[2].x = -1; screen[2].y = 3;
        load(m_parts[kPlaces + 2], screen);
        m_facesOld = true;
    }
    void draw(Part& p, const QMatrix4x4& model, bool face = false) {
        m_program->setUniformValue("uModel", model);
        m_program->setUniformValue("uFace", face ? 1.0f : 0.0f);
        p.buffer.bind();
        constexpr int sizes[] = {3, 3, 3, 1, 2};
        int at = 0;
        for (int i = 0; i < 5; ++i) {
            m_program->enableAttributeArray(i);
            m_program->setAttributeBuffer(i, GL_FLOAT, at * int(sizeof(float)), sizes[i], sizeof(models::Vertex));
            at += sizes[i];
        }
        glDrawArrays(GL_TRIANGLES, 0, p.count);
        p.buffer.release();
    }
    void paintGL() override {
        if (m_facesOld) {
            m_facesOld = false;
            for (int i = 0; i < kPlaces; ++i) {
                auto& t = m_faces[static_cast<size_t>(i)];
                t = std::make_unique<QOpenGLTexture>(m_home->face(i), QOpenGLTexture::GenerateMipMaps);
                t->setMinMagFilters(QOpenGLTexture::LinearMipMapLinear, QOpenGLTexture::Linear);
                t->setWrapMode(QOpenGLTexture::ClampToEdge);
            }
        }
        const float height = static_cast<float>(this->height() * devicePixelRatioF());
        const QColor g = HomeView::placeColor(m_home->current());
        const QVector3D glow(g.redF(), g.greenF(), g.blueF());
        m_glow += (glow - m_glow) * .12f;
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        m_back->bind();
        m_back->setUniformValue("uHeight", height);
        m_back->setUniformValue("uGlow", m_glow);
        Part& screen = m_parts[kPlaces + 2];
        screen.buffer.bind();
        m_back->enableAttributeArray(0);
        m_back->setAttributeBuffer(0, GL_FLOAT, 0, 3, sizeof(models::Vertex));
        glDrawArrays(GL_TRIANGLES, 0, 3);
        screen.buffer.release();
        m_back->release();
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        m_program->bind();
        m_program->setUniformValue("uCamera", m_home->camera(size()));
        m_program->setUniformValue("uEye", QVector3D(0, .12f, 7.4f));
        m_program->setUniformValue("uHeight", height);
        m_program->setUniformValue("uGlow", m_glow);
        m_program->setUniformValue("uTexture", 0);
        for (int pass = 0; pass < 2; ++pass) {   // in the floor, then above it
            m_program->setUniformValue("uMirror", pass == 0 ? 1.0f : 0.0f);
            if (pass) glClear(GL_DEPTH_BUFFER_BIT);
            for (int i = 0; i < kPlaces; ++i) {
                const auto c = m_home->card(i);
                if (c.light < .01f) continue;
                m_program->setUniformValue("uLight", c.light);
                draw(m_parts[kPlaces], c.matrix);
                m_faces[static_cast<size_t>(i)]->bind(0);
                draw(m_parts[kPlaces + 1], c.matrix, true);
                m_faces[static_cast<size_t>(i)]->release(0);
                QMatrix4x4 m = c.matrix;
                m.translate(0, 0, .3f);
                m.rotate(c.turn, 0, 1, 0);
                draw(m_parts[static_cast<size_t>(i)], m * models::pose(static_cast<Place>(i)));
            }
        }
        for (int i = 0; i < 5; ++i) m_program->disableAttributeArray(i);
        m_program->release();
        glDisable(GL_DEPTH_TEST);
        QPainter p(this);
        m_home->paintTexts(p, size());
    }

    HomeView* m_home;
    std::array<Part, kPlaces + 3> m_parts;
    std::array<std::unique_ptr<QOpenGLTexture>, kPlaces> m_faces;
    std::unique_ptr<QOpenGLShaderProgram> m_program, m_back;
    QVector3D m_glow;
    bool m_facesOld = true;
};

// Without OpenGL: each card a picture made once, larger or smaller.
class PlainCanvas : public QWidget {
public:
    explicit PlainCanvas(HomeView* home) : QWidget(home), m_home(home) { setAttribute(Qt::WA_TransparentForMouseEvents); }
    void newFaces() { m_cards = {}; }

private:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QLinearGradient g(0, 0, 0, height());
        g.setColorAt(0, QColor(0x24, 0x28, 0x33));
        g.setColorAt(1, QColor(0x0b, 0x0c, 0x10));
        p.fillRect(rect(), g);
        const QMatrix4x4 camera = m_home->camera(size());
        std::array<int, kPlaces> order{0, 1, 2, 3, 4, 5, 6};
        std::sort(order.begin(), order.end(), [this](int a, int b) { return m_home->card(a).matrix(2, 3) < m_home->card(b).matrix(2, 3); });
        for (const int i : order) {
            const auto c = m_home->card(i);
            if (c.light < .02f) continue;
            QPixmap& card = m_cards[static_cast<size_t>(i)];
            if (card.isNull()) {
                QImage face = m_home->face(i);
                QPainter q(&face);
                q.drawImage(QRectF(0, -10, face.width(), face.width() * 2.1 / 1.56), models::picture(static_cast<Place>(i), QSize(390, 525)));
                q.end();
                card = QPixmap::fromImage(face);
            }
            QPolygonF to;
            for (const auto& [x, y] : {std::pair{-.5f, .5f}, {.5f, .5f}, {.5f, -.5f}, {-.5f, -.5f}}) {
                const QVector3D s = (camera * c.matrix).map(QVector3D(x * HomeView::kW, y * HomeView::kH, 0));
                to << QPointF((s.x() + 1) / 2 * width(), (1 - s.y()) / 2 * height());
            }
            QTransform t;
            if (!QTransform::quadToQuad(QPolygonF({{0, 0}, {double(card.width()), 0}, {double(card.width()), double(card.height())}, {0, double(card.height())}}), to, t)) continue;
            p.save();
            p.setTransform(t, true);
            QPainterPath round;
            round.addRoundedRect(QRectF(card.rect()), 44, 44);
            p.setClipPath(round);
            if (c.light > .5f) p.fillRect(card.rect(), QColor(0x12, 0x14, 0x19));   // darker, not see-through
            p.setOpacity(c.light);
            p.drawPixmap(0, 0, card);
            p.restore();
        }
        m_home->paintTexts(p, size());
    }
    HomeView* m_home;
    std::array<QPixmap, kPlaces> m_cards;
};

bool openGl2() {
    if (qEnvironmentVariableIntValue("SECTORRIG_NO_OPENGL")) return false;
    QOpenGLContext c;
    if (!c.create()) return false;
    QOffscreenSurface s;
    s.setFormat(c.format());
    s.create();
    if (!c.makeCurrent(&s)) return false;
    const bool ok = c.isOpenGLES() || c.format().majorVersion() >= 2;
    QOpenGLShaderProgram p;   // a driver may say yes and fail: tried
    const bool shaders = ok && p.addShaderFromSourceCode(QOpenGLShader::Vertex, kBackVertex) &&
                         p.addShaderFromSourceCode(QOpenGLShader::Fragment, "void main() { gl_FragColor = vec4(1.0); }\n") && p.link();
    c.doneCurrent();
    return shaders;
}

} // namespace

QString HomeView::placeName(int i) {
    switch (static_cast<Place>(i)) {
    case Place::Guitar: return tr("Guitar");
    case Place::Bass: return tr("Bass", "the instrument");
    case Place::Voice: return tr("Vocals");
    case Place::Keys: return tr("Keyboard");
    case Place::Arrange: return tr("Arrangements");
    case Place::Vinyl: return tr("Vinyl");
    default: return tr("Album");
    }
}
QString HomeView::placeInfo(int i) {
    switch (static_cast<Place>(i)) {
    case Place::Guitar: return tr("Amplifiers, cabinets and pedals to wire as you like, tuner, recording");
    case Place::Bass: return tr("Its own amplifiers, cabinets and pedals, tuner, recording");
    case Place::Voice: return tr("Microphone preamps, de-esser, compressor, doubler, reverbs, recording");
    case Place::Keys: return tr("The sounds, the loops and the scores, with your MIDI keyboard");
    case Place::Arrange: return tr("The tracks you recorded, the mixing desk and the final master");
    case Place::Vinyl: return tr("Your records turned into files: recorded, cut in songs, cleaned of their clicks");
    default: return tr("Your finished songs in order, mastered together, for the platforms and the CD");
    }
}
QColor HomeView::placeColor(int i) {
    static const QRgb colors[] = {0xffff8a1f, 0xff3d8bff, 0xfff04f8b, 0xff22c38e, 0xffffd14d, 0xffb06bff, 0xff3fd0d8};
    return QColor(colors[i]);
}

HomeView::HomeView(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(560, 420);
    m_gl = openGl2();
    if (m_gl) m_canvas = new GlCanvas(this); else m_canvas = new PlainCanvas(this);
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, &HomeView::tick);
    setCurrent(0);
}
HomeView::~HomeView() { delete m_canvas; }

void HomeView::setCurrent(int i) {
    m_current = std::clamp(i, 0, kPlaces - 1);
    m_at = m_target = m_current;
    m_speed = 0;
    setAccessibleName(placeName(m_current));
    setAccessibleDescription(placeInfo(m_current));
    m_canvas->update();
}

double HomeView::offset(int i) const { return wrap(i - m_at); }

HomeView::CardState HomeView::card(int i) const {
    const double d = offset(i), a = std::fabs(d), s = d < 0 ? -1 : 1, near1 = std::min(a, 1.0), rest = std::max(0.0, a - 1), front = std::max(0.0, 1 - a);
    const double e = m_enter * m_enter * (3 - 2 * m_enter);
    CardState c;
    c.matrix.translate(float(s * (1.42 * near1 + 1.12 * rest)), float(.02 + .02 * std::sin(m_time * 1.1) * front), float(-1.25 * near1 - .85 * rest + .55 * front + e * 3.6 * front));
    c.matrix.rotate(float(-s * 36 * near1 + m_tilt.x() * 9 * front), 0, 1, 0);
    c.matrix.rotate(float(m_tilt.y() * 7 * front), 1, 0, 0);
    c.light = float(std::clamp(1 - .42 * near1 - .26 * rest, 0.0, 1.0) * std::clamp((2.5 - a) * 3, 0.0, 1.0) * (a < .5 ? 1 : 1 - e));
    c.turn = float(12 * std::sin(m_time * .7) * front + m_tilt.x() * 14 * front);
    return c;
}

QMatrix4x4 HomeView::camera(QSize s) const {
    const float aspect = float(s.width()) / float(std::max(1, s.height()));
    QMatrix4x4 m;
    m.perspective(aspect > 1.25f ? 27.0f : 27.0f * 1.25f / aspect, aspect, .5f, 40);
    m.lookAt({0, .12f, 7.4f}, {0, -.09f, 0}, {0, 1, 0});
    return m;
}

QImage HomeView::face(int i) const {
    const QSize size(724, 1024);
    QImage image(size, QImage::Format_RGBA8888);
    image.fill(Qt::black);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor c = placeColor(i);
    QLinearGradient g(0, 0, size.width() * .3, size.height());
    const auto dark = [&](double k) { return QColor::fromRgbF(float(.075 + c.redF() * k), float(.085 + c.greenF() * k), float(.105 + c.blueF() * k)); };
    g.setColorAt(0, dark(.30));
    g.setColorAt(.55, dark(.10));
    g.setColorAt(1, dark(.03));
    p.fillRect(image.rect(), g);
    QRadialGradient halo(size.width() * .5, size.height() * .42, size.width() * .62);
    QColor h = c;
    h.setAlphaF(.42f);
    halo.setColorAt(0, h);
    h.setAlphaF(0);
    halo.setColorAt(1, h);
    p.fillRect(image.rect(), halo);
    p.setPen(QPen(QColor(255, 255, 255, 13), 2));
    for (int r = 90; r < 900; r += 62) p.drawEllipse(QPointF(size.width() * .5, size.height() * .42), r, r);   // sound going away
    QLinearGradient foot(0, size.height() * .74, 0, size.height());
    foot.setColorAt(0, QColor(0, 0, 0, 0));
    foot.setColorAt(.5, QColor(0, 0, 0, 170));
    foot.setColorAt(1, QColor(0, 0, 0, 215));
    p.fillRect(image.rect(), foot);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(c, 7));
    p.drawRoundedRect(QRectF(image.rect()).adjusted(8, 8, -8, -8), 38, 38);
    QFont f = font();
    f.setBold(true);
    f.setPixelSize(86);
    while (f.pixelSize() > 30 && QFontMetrics(f).horizontalAdvance(placeName(i)) > size.width() - 110) f.setPixelSize(f.pixelSize() - 2);
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(QRectF(0, size.height() - 168, size.width(), 110), Qt::AlignCenter, placeName(i));
    p.fillRect(QRectF(size.width() / 2. - 46, size.height() - 56, 92, 7), c);
    return image;
}

void HomeView::paintTexts(QPainter& p, QSize s) {
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    p.setOpacity(1 - m_enter);
    QLinearGradient shade(0, s.height() - 130, 0, s.height());   // the reflections fade under the words
    shade.setColorAt(0, QColor(9, 10, 13, 0));
    shade.setColorAt(.4, QColor(9, 10, 13, 215));
    shade.setColorAt(1, QColor(9, 10, 13, 245));
    p.fillRect(QRectF(0, s.height() - 130, s.width(), 130), shade);
    QFont f = font();
    f.setPixelSize(std::clamp(s.height() / 26, 17, 30));
    f.setBold(true);
    p.setFont(f);
    p.setPen(QColor(0xf4, 0xf4, 0xf6));
    p.drawText(QRectF(0, s.height() * .025, s.width(), 40), Qt::AlignCenter, tr("What are you playing?"));
    f.setBold(false);
    f.setPixelSize(std::clamp(s.height() / 42, 13, 19));
    p.setFont(f);
    p.drawText(QRectF(20, s.height() - 78, s.width() - 40, 26), Qt::AlignCenter, p.fontMetrics().elidedText(placeInfo(m_current), Qt::ElideRight, s.width() - 40));
    f.setPixelSize(12);
    p.setFont(f);
    p.setPen(QColor(0x9a, 0xa2, 0xb0));
    p.drawText(QRectF(0, s.height() - 28, s.width(), 20), Qt::AlignCenter, tr("◀ ▶ or the wheel: choose     Enter or click: go in"));
    p.setPen(Qt::NoPen);
    for (int i = 0; i < kPlaces; ++i) {
        QColor c = i == m_current ? placeColor(i) : QColor(0x55, 0x5c, 0x69);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(s.width() / 2. + (i - (kPlaces - 1) / 2.) * 24 - (i == m_current ? 9 : 4), s.height() - 44, i == m_current ? 18 : 8, 8), 4, 4);
    }
}

void HomeView::wake() {
    if (!isVisible()) return;
    m_clock.start();
    if (!m_timer.isActive()) m_timer.start();
}

void HomeView::tick() {
    const double dt = std::min(.05, m_clock.restart() / 1000.0);
    const bool active = window()->isActiveWindow();
    if (active && m_gl) m_time += dt;
    // A spring brings the card asked for to the front.
    double left = dt;
    while (!m_down && left > 0) {
        const double h = std::min(left, .004);
        m_speed += ((m_target - m_at) * 130 - m_speed * 20) * h;
        m_at += m_speed * h;
        left -= h;
    }
    m_tilt += (m_tiltWanted - m_tilt) * std::min(1.0, dt * 9);
    if (m_entering) {
        m_enter = std::min(1.0, m_enter + dt / .32);
        if (m_enter >= 1) {
            m_entering = false;
            m_timer.stop();
            emit chosen(m_current);
            return;
        }
    }
    m_canvas->update();
    // Nothing moves any more: nothing is drawn (behind another window, or without OpenGL).
    const bool still = !m_entering && !m_down && std::fabs(m_target - m_at) < .0005 && std::fabs(m_speed) < .002 && (m_tiltWanted - m_tilt).manhattanLength() < .002;
    if (still && (!active || !m_gl)) m_timer.stop();
}

void HomeView::step(int by) {
    if (m_entering) return;
    m_target = std::round(m_target) + by;
    m_current = ((static_cast<int>(m_target) % kPlaces) + kPlaces) % kPlaces;
    setAccessibleName(placeName(m_current));
    setAccessibleDescription(placeInfo(m_current));
    wake();
}
void HomeView::enter() {
    if (m_entering) return;
    m_entering = true;
    wake();
}

int HomeView::cardAt(QPointF p) const {
    int best = -1;
    float front = -1e9f;
    const QMatrix4x4 cam = camera(size());
    for (int i = 0; i < kPlaces; ++i) {
        const CardState c = card(i);
        if (c.light < .05f) continue;
        QPolygonF q;
        for (const auto& [x, y] : {std::pair{-.5f, .5f}, {.5f, .5f}, {.5f, -.5f}, {-.5f, -.5f}}) {
            const QVector3D s = (cam * c.matrix).map(QVector3D(x * kW, y * kH, 0));
            q << QPointF((s.x() + 1) / 2 * width(), (1 - s.y()) / 2 * height());
        }
        if (q.containsPoint(p, Qt::OddEvenFill) && c.matrix(2, 3) > front) { front = c.matrix(2, 3); best = i; }
    }
    return best;
}

void HomeView::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange || e->type() == QEvent::FontChange) {
        if (m_gl) static_cast<GlCanvas*>(m_canvas)->newFaces(); else static_cast<PlainCanvas*>(m_canvas)->newFaces();
        setAccessibleName(placeName(m_current));
        setAccessibleDescription(placeInfo(m_current));
        m_canvas->update();
    } else if (e->type() == QEvent::ActivationChange) wake();
    QWidget::changeEvent(e);
}
void HomeView::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    m_enter = 0;
    m_entering = m_down = false;
    m_tilt = m_tiltWanted = {};
    setFocus();
    wake();
}
void HomeView::hideEvent(QHideEvent* e) { m_timer.stop(); QWidget::hideEvent(e); }
void HomeView::resizeEvent(QResizeEvent*) { m_canvas->setGeometry(rect()); }

void HomeView::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
    case Qt::Key_Left: step(-1); break;
    case Qt::Key_Right: step(1); break;
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space: case Qt::Key_Down: enter(); break;
    default: QWidget::keyPressEvent(e);
    }
}
void HomeView::wheelEvent(QWheelEvent* e) {
    m_wheel += std::abs(e->angleDelta().x()) > std::abs(e->angleDelta().y()) ? e->angleDelta().x() : e->angleDelta().y();
    while (m_wheel >= 120) { m_wheel -= 120; step(-1); }
    while (m_wheel <= -120) { m_wheel += 120; step(1); }
    e->accept();
}
void HomeView::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || m_entering) return;
    m_down = true;
    m_dragged = false;
    m_from = e->position();
    m_fromAt = m_at;
    m_speed = 0;
}
void HomeView::mouseMoveEvent(QMouseEvent* e) {
    m_tiltWanted = {std::clamp((e->position().x() / width() - .5) * 2, -1.0, 1.0), std::clamp((e->position().y() / height() - .5) * 2, -1.0, 1.0)};
    if (m_down && (m_dragged || std::fabs(e->position().x() - m_from.x()) > 8)) {
        m_dragged = true;
        m_at = m_fromAt - (e->position().x() - m_from.x()) / (width() * .22);
        m_target = std::round(m_at);
        m_current = ((static_cast<int>(m_target) % kPlaces) + kPlaces) % kPlaces;
    } else if (!m_down) setCursor(cardAt(e->position()) >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (!m_timer.isActive()) wake();
}
void HomeView::mouseReleaseEvent(QMouseEvent* e) {
    if (!m_down) return;
    m_down = false;
    if (m_dragged) return step(0);
    const int i = cardAt(e->position());
    if (i == m_current) enter();
    else if (i >= 0) step(static_cast<int>(wrap(i - m_current)));
}
void HomeView::leaveEvent(QEvent*) { m_tiltWanted = {}; wake(); }
