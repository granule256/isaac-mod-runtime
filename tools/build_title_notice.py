#!/usr/bin/env python3
"""Build the title notice PCX/ANM2 and a small native constants header.

Only the Python standard library and repository PCX helpers are used. Font and
game assets stay in the local dump; generated files belong to the supplied tree.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import math
import hashlib
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET

REPO_ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO_ROOT))
from tools.gamemenu_mod_row import Image, decode_pcx, encode_pcx, discover_dump_root
from tools.title_notice_paper import PaperArt, load_paper_art
from tools.notice_integrity_manifest import MANIFEST_PATH, write_manifest, install_cached_assets
from tools.png_to_pcx import _decode as decode_png

PAPER_WIDTH, PAPER_HEIGHT = 336, 216
MAX_PAGES = 32
ASSET_PATH = "gfx/ui/main menu/isaac-switch/nnotice.anm2"
LANGUAGES = ("en", "de", "es", "fr", "jp", "kr", "ru", "zh")
DEFAULT_UI = {"entry": "兼容层说明", "footer_locked": "请先读完 | L/R 翻页",
              "footer_auto": "长按 B 关闭 | L/R 翻页", "footer_manual": "B 关闭 | L/R 翻页"}
DEFAULT_SETTINGS_UI = {
    "entry": "Runtime Settings", "header": "Runtime Settings",
    "console": "Console", "repentogon": "REPENTOGON",
    "network_mode": "Network Mode",
    "guide": "How to play", "view": "View", "guide_help": "Console, REPENTOGON, Network Mode and touch controls.",
    "footer": "A: toggle  B: close",
    "on": "On", "off": "Off",
    "offline": "Offline", "online": "Online",
    "on_saving": "On - saving", "off_saving": "Off - saving",
    "on_reload": "On - restart required", "off_reload": "Off - restart required",
    "save_failed": "Save failed", "unavailable": "Unavailable",
    "network_help": "Off: Daily practice with mods.",
}
SETTINGS_UI = {
    "en": DEFAULT_SETTINGS_UI,
    "de": {**DEFAULT_SETTINGS_UI, "entry": "Laufzeit-Einstellungen",
           "header": "Laufzeit-Einstellungen",
           "footer": "A: umschalten  B: schliessen"},
    "es": {**DEFAULT_SETTINGS_UI, "entry": "Ajustes de ejecución",
           "header": "Ajustes de ejecución", "footer": "A: cambiar  B: cerrar"},
    "fr": {**DEFAULT_SETTINGS_UI, "entry": "Paramètres d’exécution",
           "header": "Paramètres d’exécution", "footer": "A : changer  B : fermer"},
    "jp": {**DEFAULT_SETTINGS_UI, "entry": "実行環境設定", "header": "実行環境設定",
           "console": "コンソール", "footer": "A: 切替  B: 閉じる",
           "on": "オン", "off": "オフ", "on_saving": "オン（保存中）",
           "off_saving": "オフ（保存中）",
           "on_reload": "オン（再読込が必要）", "off_reload": "オフ（再読込が必要）",
           "save_failed": "保存失敗", "unavailable": "利用不可"},
    "kr": {**DEFAULT_SETTINGS_UI, "entry": "런타임 설정", "header": "런타임 설정",
           "console": "콘솔", "footer": "A: 전환  B: 닫기",
           "on": "켜짐", "off": "꺼짐", "on_saving": "켜짐 (저장 중)",
           "off_saving": "꺼짐 (저장 중)", "on_reload": "켜짐 (재로드 필요)",
           "off_reload": "꺼짐 (재로드 필요)", "save_failed": "저장 실패",
           "unavailable": "사용 불가"},
    "ru": {**DEFAULT_SETTINGS_UI, "entry": "Настройки среды",
           "header": "Настройки среды", "console": "Консоль",
           "footer": "A: переключить  B: закрыть"},
    "zh": {**DEFAULT_SETTINGS_UI, "entry": "兼容层设置", "header": "兼容层设置",
           "console": "控制台", "repentogon": "忏悔龙扩展",
           "network_mode": "联网模式", "network_help": "关闭后可带模组进行每日练习。", "footer": "A 确认  B 关闭",
           "guide": "使用说明", "view": "查看", "guide_help": "控制台、忏悔龙、联网模式和触摸操作。",
           "on": "开", "off": "关", "on_saving": "开（保存中）",
           "off_saving": "关（保存中）", "on_reload": "开（需重启）",
           "off_reload": "关（需重启）", "save_failed": "保存失败",
           "unavailable": "不可用"},
}
# Short focused tooltip and separate explanatory copy keep the switch compact.
SETTINGS_HINTS = {
    "en": ("Settings", "Up/Down: select  A: confirm  B: back", "Applies immediately in game.",
           "Changes apply after restarting.", "Saving...", "Currently Off; restart to apply.",
           "Currently On; restart to apply.", "Not saved. Toggle again to retry.", "Extension is not active."),
    "de": ("Einstellungen", "Hoch/Runter  A: ändern  B: zurück", "Im Spiel sofort wirksam.",
           "Änderung nach einem Neustart.", "Wird gespeichert...", "Jetzt aus; Neustart erforderlich.",
           "Jetzt an; Neustart erforderlich.", "Nicht gespeichert. Erneut versuchen.", "Erweiterung ist nicht aktiv."),
    "es": ("Ajustes", "Arriba/Abajo  A: cambiar  B: volver", "Se aplica de inmediato en partida.",
           "Reinicia para aplicar los cambios.", "Guardando...", "Ahora apagado; reinicia para aplicar.",
           "Ahora encendido; reinicia para aplicar.", "No guardado. Vuelve a intentarlo.", "La extensión no está activa."),
    "fr": ("Réglages", "Haut/Bas  A : changer  B : retour", "Effet immédiat en partie.",
           "Redémarre pour appliquer le réglage.", "Enregistrement...", "Inactif ; redémarre pour appliquer.",
           "Actif ; redémarre pour appliquer.", "Non enregistré. Réessaie.", "Extension inactive."),
    "jp": ("設定", "上下 選択  A 切替  B 戻る", "ゲーム中にすぐ反映されます。",
           "変更はゲームの再起動後に反映。", "保存中…", "現在オフ。再起動後に設定を反映。",
           "現在オン。再起動後に設定を反映。", "保存失敗。もう一度切り替えてください。", "拡張機能は動作していません。"),
    "kr": ("설정", "위/아래 선택  A 전환  B 뒤로", "게임에서 즉시 적용됩니다.",
           "게임을 재시작하면 적용됩니다.", "저장 중...", "현재 꺼짐. 재시작 후 설정 적용.",
           "현재 켜짐. 재시작 후 설정 적용.", "저장 실패. 다시 전환하세요.", "확장 기능이 비활성 상태입니다."),
    "ru": ("Настройки", "Вверх/вниз  A: сменить  B: назад", "В игре применяется сразу.",
           "Изменение после перезапуска игры.", "Сохранение...", "Сейчас выкл.; нужен перезапуск.",
           "Сейчас вкл.; нужен перезапуск.", "Не сохранено. Повторите попытку.", "Расширение не активно."),
    "zh": ("设置", "↑↓ 选择  A 确认  B 返回", "控制台在游戏中使用，切换立即生效。",
           "修改后需重新启动游戏才能生效。", "正在保存…", "当前关闭，重启游戏后应用设置。",
           "当前开启，重启游戏后应用设置。", "保存失败，请再次切换重试。", "扩展尚未启用，请检查运行环境。"),
}
for _code, _copy in SETTINGS_HINTS.items():
    _short, _footer, _console, _rgon, _saving, _on, _off, _failed, _unavailable = _copy
    SETTINGS_UI[_code].update(entry_short=_short, footer=_footer, console_help=_console,
        repentogon_help=_rgon,
        on_saving=_saving, off_saving=_saving, on_reload=_on,
        off_reload=_off, save_failed=_failed, unavailable=_unavailable)

for _code, (_triple, _fg) in {
    "en": ("Triple buffering", "Frame generation"),
    "de": ("Dreifachpuffer", "Zwischenbilder"),
    "es": ("Triple búfer", "Generar cuadros"),
    "fr": ("Triple tampon", "Images générées"),
    "jp": ("トリプルバッファ", "フレーム生成"),
    "kr": ("삼중 버퍼링", "프레임 생성"),
    "ru": ("Тройной буфер", "Генерация кадров"),
    "zh": ("三重缓冲", "自动补帧"),
}.items():
    SETTINGS_UI[_code].update(triple=_triple, generation=_fg)

# Atlas-local crops; the notice booklet above this block keeps its original art.
SETTINGS_FRAMES = {
    "SettingsPaper": (0, 0, 288, 176, 144, 88),
    "SettingsEntry": (336, 0, 32, 32, 16, 16),
    "SettingsEntrySelected": (372, 0, 32, 32, 16, 16),
    "SettingsSelection": (408, 0, 16, 18, 0, 0),
    "SettingsTooltip": (432, 0, 200, 20, 0, 0),
    "SettingsHeader": (336, 36, 264, 22, 0, 0),
    "SettingsConsole": (336, 62, 112, 18, 0, 0),
    "SettingsConsoleSelected": (452, 62, 112, 18, 0, 0),
    "SettingsRepentogon": (336, 84, 144, 18, 0, 0),
    "SettingsRepentogonSelected": (484, 84, 144, 18, 0, 0),
    "SettingsDailyChallenge": (336, 106, 144, 18, 0, 0),
    "SettingsDailyChallengeSelected": (484, 106, 144, 18, 0, 0),
    "SettingsOn": (336, 130, 48, 24, 0, 0),
    "SettingsOff": (388, 130, 48, 24, 0, 0),
    "SettingsOnline": (336, 160, 72, 24, 0, 0),
    "SettingsOffline": (412, 160, 72, 24, 0, 0),
    "SettingsOnSaving": (336, 190, 264, 18, 0, 0),
    "SettingsOffSaving": (336, 210, 264, 18, 0, 0),
    "SettingsOnReload": (336, 230, 264, 18, 0, 0),
    "SettingsOffReload": (336, 250, 264, 18, 0, 0),
    "SettingsSaveFailed": (336, 270, 264, 18, 0, 0),
    "SettingsUnavailable": (336, 290, 264, 18, 0, 0),
    "SettingsConsoleHelp": (336, 310, 264, 18, 0, 0),
    "SettingsRepentogonHelp": (336, 330, 264, 18, 0, 0),
    "SettingsDailyChallengeHelp": (336, 350, 264, 18, 0, 0),
    "SettingsFooter": (336, 370, 264, 18, 0, 0),
    "SettingsGuideRow": (0, 180, 144, 18, 0, 0),
    "SettingsGuideRowSelected": (148, 180, 144, 18, 0, 0),
    "SettingsView": (0, 204, 72, 24, 0, 0),
    "SettingsGuideHelp": (0, 232, 264, 18, 0, 0),
    "SettingsTripleBuffer": (0, 256, 144, 18, 0, 0),
    "SettingsTripleBufferSelected": (148, 256, 144, 18, 0, 0),
    "SettingsFrameGeneration": (0, 278, 144, 18, 0, 0),
    "SettingsFrameGenerationSelected": (148, 278, 144, 18, 0, 0),
}
SETTINGS_INK = (27, 24, 21, 255)

GUIDE_TOP = 400
BASE_GUIDE_COPY = {
    "en": {
        "tabs": ("Console", "REPENTOGON", "Network Mode"),
        "footer": "Left / Right: pages   B: back",
        "pages": (
            ("In a run, hold A + B for about 0.8 s by default.",
             "A opens the keyboard. Confirm to run a command.",
             "Up / Down browse history. B closes the console.",
             "With REPENTOGON on, X cycles suggestions."),
            ("Provides extra features that some PC mods need.",
             "Enable REPENTOGON here, then restart the game.",
             "Support depends on the mod and its version."),
            ("On enables online play, ranked Daily Runs and leaderboards.",
             "Off lets you press X in the main menu to practice with mods.",
             "I provide the online service personally. Its stability and continued availability are not guaranteed."),
        ),
    },
    "zh": {
        "tabs": ("控制台", "忏悔龙", "联网模式"),
        "footer": "← → 翻页   B 返回设置",
        "pages": (
            ("局内默认同时长按 A + B 约 0.8 秒打开控制台。",
             "按 A 打开软键盘，确认输入后执行命令。",
             "按 ↑ / ↓ 翻看历史命令，按 B 关闭控制台。",
             "开启忏悔龙后，按 X 循环切换补全候选。"),
            ("为部分 PC 模组提供运行所需的扩展功能。",
             "在设置中开启忏悔龙，重启游戏后生效。",
             "兼容范围因模组和版本而异。"),
            ("开启后可联机、参加正式每日挑战和查看榜单。",
             "关闭后可在主菜单按 X，带模组直接进入每日练习。",
             "联机服务由我个人提供，无法保证稳定性，也无法保证长期持续提供。"),
        ),
    },
}

TOUCH_GUIDE = {
    "en": ("Touch controls", (
        "For mods only. Controller input takes priority.",
        "Tap or hold for left click. Hold and slide to drag.",
        "Tap with 2 fingers to right-click or 3 to middle-click.",
        "Slide 2 fingers to scroll (requires REPENTOGON).",
        "Hold 4 fingers for 0.7 s to toggle touchpad mode.",
        "Slide to hover. Tap twice and hold the second tap to drag.",
        "Hold 5 fingers for 1 s to toggle aim (off by default).",
        "With touch aim on, hold a target to fire.",
    )),
    "zh": ("触摸操作", (
        "仅启用模组时生效，手柄优先。",
        "单指轻点或长按模拟左键，按住滑动可拖动。",
        "双指轻点为右键，三指轻点为中键。",
        "双指滑动模拟滚轮，需启用忏悔龙。",
        "四指长按约 0.7 秒切换触控板模式。",
        "单指滑动可悬停。轻点两次，第二次按住拖动。",
        "五指长按约 1 秒开关触摸瞄准，默认关闭。",
        "开启瞄准后，按住屏幕上的目标即可射击。",
    )),
    "de": ("Touch", (
        "Nur mit Mods.",
        "Tippen oder halten für Linksklick. Zum Ziehen wischen.",
        "2 Finger tippen für Rechtsklick, 3 für Mittelklick.",
        "Mit 2 Fingern scrollen (nur mit REPENTOGON).",
        "4 Finger 0,7 s halten für den Touchpad-Wechsel.",
        "Wischen zum Zeigen. Doppeltippen und halten zum Ziehen.",
        "5 Finger 1 s halten schaltet Touch-Zielen um (anfangs aus).",
        "Ziel zum Schießen halten. Controller hat Vorrang.",
    )),
    "es": ("Control táctil", (
        "Solo con mods.",
        "Toca para el clic izquierdo. Desliza sin soltar para arrastrar.",
        "Toca con 2 dedos para el clic derecho o 3 para el central.",
        "Desliza 2 dedos para desplazarte (requiere REPENTOGON).",
        "Mantén 4 dedos 0,7 s para alternar el panel táctil.",
        "Desliza el cursor. Toca dos veces y mantén para arrastrar.",
        "5 dedos 1 s para alternar la mira táctil (apagada al inicio).",
        "Mantén el objetivo para disparar. El mando tiene prioridad.",
    )),
    "fr": ("Tactile", (
        "Avec mods uniquement.",
        "Clic gauche en touchant. Glissez sans lâcher pour déplacer.",
        "Touchez à 2 doigts pour un clic droit, à 3 pour un clic central.",
        "Glissez à 2 doigts pour défiler (avec REPENTOGON).",
        "Maintenez 4 doigts 0,7 s pour basculer en mode pavé tactile.",
        "Glissez pour survoler. Tapez deux fois et tenez pour déplacer.",
        "5 doigts 1 s pour la visée tactile (désactivée par défaut).",
        "Maintenez la cible pour tirer. La manette est prioritaire.",
    )),
    "jp": ("タッチ操作", (
        "MOD有効時のみ。",
        "1本指でタップして左クリック。押したまま動かすとドラッグ。",
        "2本指でタップして右クリック、3本指で中央クリック。",
        "2本指でスライドしてスクロール（要REPENTOGON）。",
        "4本指で約0.7秒長押しでタッチパッドを切替。",
        "スライドでカーソル移動。2回タップし、2回目を押したままドラッグ。",
        "5本指で約1秒長押しで照準を切替（初期はオフ）。",
        "標的を長押しで射撃。コントローラー優先。",
    )),
    "kr": ("터치 조작", (
        "모드 사용 시에만 적용.",
        "탭하면 왼쪽 클릭, 누른 채 움직이면 드래그.",
        "두 손가락으로 탭하면 오른쪽 클릭, 세 손가락은 가운데 클릭.",
        "두 손가락으로 밀면 스크롤 (REPENTOGON 필요).",
        "네 손가락으로 0.7초 누르면 터치패드 모드 전환.",
        "밀어서 커서 이동. 두 번 탭한 뒤 두 번째 탭을 누른 채 드래그.",
        "다섯 손가락으로 1초 누르면 터치 조준 전환 (기본 꺼짐).",
        "목표를 길게 누르면 발사. 컨트롤러 입력 우선.",
    )),
    "ru": ("Касания", (
        "Только с модами. Ведите пальцем для наведения.",
        "Касание — левый клик. Ведите для перетаскивания.",
        "Касание 2 пальцами — правая кнопка, 3 — средняя.",
        "Прокрутка двумя пальцами (нужен REPENTOGON).",
        "Держите 4 пальца 0,7 с для смены режима тачпада.",
        "Для переноса коснитесь дважды и удерживайте.",
        "5 пальцев на 1 с — переключить прицел (изначально выкл.).",
        "Удерживайте цель для стрельбы. Геймпад имеет приоритет.",
    )),
}
GUIDE_COPY = {}
for _lang, (_tab, _gestures) in TOUCH_GUIDE.items():
    _guide = BASE_GUIDE_COPY.get(_lang, BASE_GUIDE_COPY["en"])
    GUIDE_COPY[_lang] = {
        "tabs": (*_guide["tabs"], _tab),
        "footer": _guide["footer"],
        "pages": (*_guide["pages"], _gestures),
    }

RESOURCE_ROOT = Path("atmosphere/contents/010021C000B6A000/romfs/rp_patch")
INK = (49, 36, 32, 255)
RED = (132, 28, 25, 255)
MUTED = (103, 83, 76, 255)
SUPPORT_CODES = ("wechat", "alipay", "kofi")
SUPPORT_X = (25, 123, 221)


@dataclass(frozen=True)
class Glyph:
    x: int
    y: int
    width: int
    height: int
    xoffset: int
    yoffset: int
    advance: int
    rows: tuple[str, ...] = ()


@dataclass
class Font:
    line_height: int
    glyphs: dict[int, Glyph]
    image: Image

    def glyph(self, char: str) -> Glyph:
        try:
            return self.glyphs[ord(char)]
        except KeyError:
            # The bundled CJK font lacks the last character of the FG label.
            if char == "帧":
                return Glyph(0, 0, 9, 9, 0, 3, 10, (
                    "010000100", "010000111", "111000100",
                    "111011111", "111010101", "111010101",
                    "110010101", "010001010", "010010001"))
            raise ValueError(f"missing glyph U+{ord(char):04X} ({char!r})") from None

    def width(self, text: str) -> int:
        return sum(self.glyph(c).advance for c in text if c != "\n")


@dataclass(frozen=True)
class TextLine:
    text: str
    x: int
    y: int
    section: int
    paragraph: int
    kind: str


def load_font(path: Path, *, bitmap: bool = True) -> Font:
    """Read binary BMFont v3, with one case-insensitively located PCX page."""
    data = path.read_bytes()
    if data[:4] != b"BMF\x03":
        raise ValueError(f"{path}: expected binary BMFont v3")
    blocks = {}
    cursor = 4
    while cursor < len(data):
        if cursor + 5 > len(data):
            raise ValueError("truncated BMFont block header")
        kind, size = struct.unpack_from("<BI", data, cursor)
        cursor += 5
        if cursor + size > len(data):
            raise ValueError("truncated BMFont block")
        blocks[kind] = data[cursor:cursor + size]
        cursor += size
    if not all(i in blocks for i in (2, 3, 4)) or len(blocks[2]) < 15:
        raise ValueError("BMFont missing common, pages or chars block")
    line_height, _, width, height, pages = struct.unpack_from("<HHHHH", blocks[2])
    if pages != 1 or line_height <= 0:
        raise ValueError("title notice requires a positive-height single-page font")
    page_name = blocks[3].split(b"\0")[0].decode("utf-8")
    page = next((p for p in path.parent.iterdir() if p.name.casefold() == page_name.casefold()), None)
    if page is None:
        raise ValueError(f"BMFont bitmap not found: {page_name}")
    image = decode_pcx(str(page)) if bitmap else Image(0, 0, bytearray())
    if bitmap and (width, height) != (image.width, image.height):
        raise ValueError("BMFont bitmap dimensions do not match common block")
    if len(blocks[4]) % 20:
        raise ValueError("BMFont chars block is not a multiple of 20 bytes")
    glyphs = {}
    for offset in range(0, len(blocks[4]), 20):
        code, x, y, w, h, xo, yo, advance, page_id, _ = struct.unpack_from("<IHHHHhhhBB", blocks[4], offset)
        if page_id != 0 or x + w > width or y + h > height or advance < 0:
            raise ValueError(f"invalid BMFont glyph U+{code:04X}")
        glyphs[code] = Glyph(x, y, w, h, xo, yo, advance)
    return Font(line_height, glyphs, image)


def wrap_text(text: str, font: Font, max_width: int, *, prefer_words: bool = True) -> list[str]:
    """Prefer whitespace breaks; fall back to glyphs without losing characters."""
    lines, current, width = [], "", 0
    for char in text:
        if char == "\n":
            lines.append(current + char)
            current, width = "", 0
            continue
        glyph = font.glyph(char)
        if glyph.advance > max_width or glyph.width > max_width:
            raise ValueError(f"glyph U+{ord(char):04X} is wider than the {max_width}px text area")
        while current and width + glyph.advance > max_width:
            # Retain the separating whitespace on the preceding line. CJK and
            # words longer than a line still split at a glyph boundary.
            split = max((i + 1 for i, c in enumerate(current) if c.isspace()), default=0) if prefer_words else 0
            if split and current[:split].strip():
                lines.append(current[:split])
                current = current[split:]
                width = font.width(current)
            else:
                lines.append(current)
                current, width = "", 0
        current += char
        width += glyph.advance
    if current or not lines:
        lines.append(current)
    return lines


def paginate(content: dict, font: Font) -> list[list[TextLine]]:
    """Lay out sections at a fixed font size; retain source paragraph identity."""
    pages: list[list[TextLine]] = [[]]
    y = 49
    step = font.line_height + 2
    for si, section in enumerate(content["sections"]):
        if section.get("page_break_before") and pages[-1]:
            if len(pages) >= MAX_PAGES:
                raise ValueError("title notice exceeds 32 pages; split or shorten the content")
            pages.append([])
            y = 49
        elif si:
            y += 4
        kind = section.get("kind", "body")
        for pi, paragraph in enumerate(section["paragraphs"]):
            for text in wrap_text(paragraph, font, 280, prefer_words=content.get("language") not in ("jp", "zh")):
                if y + font.line_height > 185:
                    if len(pages) >= MAX_PAGES:
                        raise ValueError("title notice exceeds 32 pages; split or shorten the content")
                    pages.append([])
                    y = 49
                x = (PAPER_WIDTH - font.width(text)) // 2 if kind == "free" else 28
                pages[-1].append(TextLine(text, x, y, si, pi, kind))
                y += step
    # Append after ALL body pagination, so later sections cannot displace it.
    if support := content.get("support"):
        if len(pages) >= MAX_PAGES:
            raise ValueError("title notice exceeds 32 pages; split or shorten the content")
        if len(support["labels"]) != len(SUPPORT_CODES):
            raise ValueError("notice support requires WeChat, Alipay and Ko-fi labels")
        tail = []
        for x, label in zip(SUPPORT_X, support["labels"]):
            if not label or font.width(label) > 90:
                raise ValueError("notice support label is empty or wider than 90px")
            tail.append(TextLine(label, x + (90 - font.width(label)) // 2, 141,
                                 len(content["sections"]), -1, "support"))
        url = support["github"]
        if not url.startswith("https://github.com/") or url.count("/") != 4:
            raise ValueError("notice support requires a GitHub repository URL")
        owner, repo = url.removeprefix("https://").rsplit("/", 1)
        for text, top in [("GitHub: " + owner + "/", 157), (repo, 172)]:
            if font.width(text) > 280 or font.line_height > 13:
                raise ValueError("notice support link does not fit the final page")
            tail.append(TextLine(text, (336 - font.width(text)) // 2, top,
                                 len(content["sections"]), -1, "support"))
        pages.append(tail)
    return pages


def rectangle(image: Image, x: int, y: int, width: int, height: int, color: tuple) -> None:
    for py in range(max(y, 0), min(y + height, image.height)):
        for px in range(max(x, 0), min(x + width, image.width)):
            image.set_pixel(px, py, color)


def draw_text(image: Image, font: Font, text: str, x: int, y: int, color: tuple = INK) -> None:
    for char in text:
        if char == "\n":
            continue
        glyph = font.glyph(char)
        for gy in range(glyph.height):
            for gx in range(glyph.width):
                px, py = x + glyph.xoffset + gx, y + glyph.yoffset + gy
                if not (0 <= px < image.width and 0 <= py < image.height):
                    raise ValueError(f"text glyph {char!r} extends outside generated atlas")
                # Lanapixel contains white faces, opaque black outlines and
                # black drop shadows. White RGB is the face coverage; alpha
                # alone would merge adjacent 13px outlines at 10px advance.
                # RGB is already premultiplied, so do not multiply alpha twice.
                a = (int(glyph.rows[gy][gx]) * 255 if glyph.rows else
                     max(font.image.pixel(glyph.x + gx, glyph.y + gy)[:3]))
                if a:
                    dst = image.pixel(px, py)
                    # Both bitmap and destination use premultiplied RGBA.
                    alpha = a * color[3] // 255
                    rgb = [(color[c] * alpha + dst[c] * (255 - alpha) + 127) // 255 for c in range(3)]
                    image.set_pixel(px, py, (*rgb, alpha + dst[3] * (255 - alpha) // 255))
        x += glyph.advance


def paper(image: Image, x: int, y: int, width: int, height: int) -> None:
    """Legacy fixture/preview fill; production localized builds require PaperArt."""
    for py in range(height):
        for px in range(width):
            inset = 2 + ((py // 11) % 3)
            top = 2 + ((px // 13) % 3)
            if inset <= px < width - inset and top <= py < height - top:
                edge = px in (inset, width - inset - 1) or py in (top, height - top - 1)
                grain = -3 if (px * 17 + py * 29) % 97 == 0 else 0
                color = (104, 81, 68, 255) if edge else (228 + grain, 213 + grain, 202 + grain, 255)
                image.set_pixel(x + px, y + py, color)


def _frame(parent, *, delay=1, x=0, y=0, xs=100, ys=100, rotation=0, interpolate=False, alpha=255, crop=None):
    attributes = {"XPosition": x, "YPosition": y, "XScale": xs, "YScale": ys,
                  "Delay": delay, "Visible": "true", "RedTint": 255, "GreenTint": 255,
                  "BlueTint": 255, "AlphaTint": alpha, "RedOffset": 0, "GreenOffset": 0,
                  "BlueOffset": 0, "Rotation": rotation, "Interpolated": str(interpolate).lower()}
    if crop:
        cx, cy, w, h, pivot_x, pivot_y = crop
        attributes.update(XCrop=cx, YCrop=cy, Width=w, Height=h, XPivot=pivot_x, YPivot=pivot_y)
    return ET.SubElement(parent, "Frame", {key: str(value) for key, value in attributes.items()})


def make_anm2(page_count: int, support_y: int, settings_y: int,
              basename: str = "nnotice") -> bytes:
    actor = ET.Element("AnimatedActor")
    ET.SubElement(actor, "Info", CreatedBy="Isaac Switch Runtime", Version="18", Fps="30")
    content = ET.SubElement(actor, "Content")
    ET.SubElement(ET.SubElement(content, "Spritesheets"), "Spritesheet", Path=f"{basename}.pcx", Id="0")
    ET.SubElement(ET.SubElement(content, "Layers"), "Layer", Name="Paper", Id="0", SpritesheetId="0")
    ET.SubElement(content, "Nulls")
    ET.SubElement(content, "Events")
    animations = ET.SubElement(actor, "Animations", DefaultAnimation="Idle_0")

    def animation(name, crop, keys, *, y=0, alpha=255):
        total = sum(k[3] for k in keys)
        anim = ET.SubElement(animations, "Animation", Name=name, FrameNum=str(total), Loop="false")
        roots = ET.SubElement(anim, "RootAnimation")
        for x, xs, ys, delay, rotation in keys:
            _frame(roots, x=x, xs=xs, ys=ys, delay=delay, rotation=rotation, interpolate=len(keys) > 1)
        layer = ET.SubElement(ET.SubElement(anim, "LayerAnimations"), "LayerAnimation", LayerId="0", Visible="true")
        _frame(layer, crop=crop, delay=total, y=y, alpha=alpha)
        ET.SubElement(anim, "NullAnimations")
        ET.SubElement(anim, "Triggers")

    idle = [(0, 100, 100, 1, 0)]
    motion = {
        "Open": [(-700, 160, 40, 5, 0), (-176, 120, 80, 2, 0), (0, 80, 120, 2, 0), (0, 100, 100, 1, 0)],
        "Idle": idle,
        "Close": [(0, 100, 100, 2, 0), (0, 80, 120, 1, 0), (176, 120, 80, 6, 0), (700, 160, 40, 1, 0)],
        "FlipOut": [(0, 100, 100, 1, 0), (0, 65, 103, 1, 1), (0, 12, 106, 1, 2)],
        "FlipIn": [(0, 12, 106, 1, -2), (0, 65, 103, 1, -1), (0, 100, 100, 1, 0)],
    }
    for index in range(page_count):
        crop = ((index % 2) * PAPER_WIDTH, (index // 2) * PAPER_HEIGHT, PAPER_WIDTH, PAPER_HEIGHT, 168, 108)
        for name, keys in motion.items():
            animation(f"{name}_{index}", crop, keys)
    animation("Entry", (0, support_y, 120, 26, 60, 13), idle)
    animation("EntrySelected", (120, support_y, 120, 26, 60, 13), idle)
    animation("FooterAuto", (0, support_y + 26, 336, 18, 168, 0), idle, y=82)
    animation("FooterManual", (336, support_y + 26, 336, 18, 168, 0), idle, y=82)
    animation("FooterLocked", (0, support_y + 44, 336, 18, 168, 0), idle, y=82)
    animation("Progress", (0, support_y + 62, 60, 3, 0, 0), idle)
    animation("Dim", (60, support_y + 62, 1, 1, 0, 0), idle, alpha=140)
    for name, (x, y, width, height, px, py) in SETTINGS_FRAMES.items():
        animation(name, (x, settings_y + y, width, height, px, py), idle)
    for index in range(len(GUIDE_COPY["en"]["pages"])):
        animation(f"SettingsGuide_{index}", ((index % 2) * PAPER_WIDTH,
            settings_y + GUIDE_TOP + (index // 2) * PAPER_HEIGHT,
            PAPER_WIDTH, PAPER_HEIGHT, PAPER_WIDTH // 2, PAPER_HEIGHT // 2), idle)
    ET.indent(actor, space="  ")
    return ET.tostring(actor, encoding="utf-8", xml_declaration=True) + b"\n"


def validate_labels(content: dict, font: Font) -> None:
    """Apply the same required-label checks to header-only and rendered builds."""
    labels = [(content["title"], 300, "title"),
              (content.get("subtitle", "{version}").replace("{version}", content["version"]), 300, "subtitle")]
    if support := content.get("support"):
        labels.extend([(support["title"], 300, "support title"),
                       (support["message"], 300, "support message")])
    ui = content.get("ui", DEFAULT_UI)
    labels.append((ui["entry"], 75, "entry"))
    labels.extend((ui[key], 260, key) for key in ("footer_locked", "footer_auto", "footer_manual"))
    settings_ui = {**DEFAULT_SETTINGS_UI, **content.get("settings_ui", {})}
    labels.extend((settings_ui[key], limit, f"settings {key}") for key, limit in (
        ("entry", 192), ("entry_short", 184), ("header", 256), ("console", 104),
        ("repentogon", 136), ("network_mode", 136), ("footer", 256),
        ("triple", 136), ("generation", 136),
        ("on", 40), ("off", 40), ("online", 64), ("offline", 64),
        ("console_help", 256), ("repentogon_help", 256), ("on_saving", 256),
        ("network_help", 256),
        ("guide", 136), ("view", 56), ("guide_help", 256),
        ("off_saving", 256), ("on_reload", 256), ("off_reload", 256),
        ("save_failed", 256), ("unavailable", 256)))
    for text, limit, name in labels:
        width = font.width(text)
        if not text or "\n" in text or width > limit:
            raise ValueError(f"notice {name} is empty, multiline or wider than {limit}px ({width}px)")
    # These invariant symbols are also painted into the atlas.
    font.width("0123456789/A?")

    settings_guide_lines(content, font)


def settings_guide_lines(content: dict, font: Font) -> list[list[tuple[str, int]]]:
    language = content.get("language", "en")
    copy = GUIDE_COPY.get(language, GUIDE_COPY["en"])
    font.width(copy["footer"])
    for tab in copy["tabs"]:
        if font.width(tab) > 72:
            raise ValueError(f"settings guide tab too wide: {tab}")
    pages = []
    for paragraphs in copy["pages"]:
        gap = 1 if len(paragraphs) > 6 else 5
        y = 66
        lines = []
        for paragraph in paragraphs:
            for line in wrap_text(paragraph, font, 284, prefer_words=language != "zh"):
                lines.append((line, y))
                y += font.line_height
            y += gap
        if y - gap > 183:
            raise ValueError(f"settings guide body too tall for {language}")
        pages.append(lines)
    return pages


def render_asset(content: dict, font: Font, basename: str = "nnotice",
                 paper_art: PaperArt | None = None) -> tuple[dict, bytes, bytes]:
    validate_labels(content, font)
    pages = paginate(content, font)
    support_y = ((len(pages) + 1) // 2) * PAPER_HEIGHT
    settings_y = support_y + 65
    atlas_height = settings_y + GUIDE_TOP + 2 * PAPER_HEIGHT
    atlas = Image(672, atlas_height, bytearray(672 * atlas_height * 4))
    for index, lines in enumerate(pages):
        x, y = (index % 2) * PAPER_WIDTH, (index // 2) * PAPER_HEIGHT
        (paper_art.paint if paper_art else paper)(atlas, x, y, PAPER_WIDTH, PAPER_HEIGHT)
        title = content["title"]
        subtitle = content.get("subtitle", "{version}").replace("{version}", content["version"])
        support = content.get("support") if lines and lines[0].kind == "support" else None
        if support:
            title, subtitle = support["title"], support["message"]
        for text, top, color in [(title, 14, INK), (subtitle, 29, MUTED)]:
            if font.width(text) > 300:
                raise ValueError("notice title/subtitle is wider than 300px")
            draw_text(atlas, font, text, x + (336 - font.width(text)) // 2, y + top, color)
        rectangle(atlas, x + 27, y + 44, 281, 1, MUTED)
        if support:
            for name, left in zip(SUPPORT_CODES, SUPPORT_X):
                path = Path(__file__).with_name("title_notice_support") / f"{name}.png"
                width, height, rgba = decode_png(path.read_bytes())
                if (width, height) != (90, 90):
                    raise ValueError(f"notice support {name} must be 90x90px")
                for row in range(height):
                    start = ((y + 49 + row) * atlas.width + x + left) * 4
                    atlas.rgba[start:start + width * 4] = rgba[row * width * 4:(row + 1) * width * 4]
        for line in lines:
            if line.kind == "warning":
                rectangle(atlas, x + 22, y + line.y - 1, 292, font.line_height + 2, (215, 193, 178, 255))
                rectangle(atlas, x + 22, y + line.y - 1, 2, font.line_height + 2, RED)
            draw_text(atlas, font, line.text, x + line.x, y + line.y, RED if line.kind in ("warning", "free") else INK)
        count = f"{index + 1}/{len(pages)}"
        draw_text(atlas, font, count, x + 313 - font.width(count), y + 190, MUTED)
        rectangle(atlas, x + 27, y + 186, 281, 1, MUTED)
    for selected, ex in [(False, 0), (True, 120)]:
        (paper_art.paint if paper_art else paper)(atlas, ex, support_y, 120, 26)
        draw_text(atlas, font, content.get("ui", DEFAULT_UI)["entry"], ex + 20, support_y + 6, INK)
        draw_text(atlas, font, "A" if selected else "?", ex + 103, support_y + 6, RED if selected else INK)
        if selected:
            rectangle(atlas, ex + 19, support_y + 20, 72, 1, RED)
            for i in range(5):
                rectangle(atlas, ex + 9, support_y + 8 + i, i + 1, 1, INK)
                rectangle(atlas, ex + 9, support_y + 13 + i, 5 - i, 1, INK)
    ui = content.get("ui", DEFAULT_UI)
    footers = [(0, support_y + 26, ui["footer_auto"]),
               (336, support_y + 26, ui["footer_manual"]),
               (0, support_y + 44, ui["footer_locked"])]
    for footer_x, footer_y, text in footers:
        if font.width(text) > 260:
            raise ValueError("footer text is wider than 260px")
        draw_text(atlas, font, text, footer_x + 19, footer_y, INK)
    rectangle(atlas, 0, support_y + 62, 60, 3, INK)
    rectangle(atlas, 60, support_y + 62, 1, 1, (0, 0, 0, 255))

    paint = paper_art.paint if paper_art else paper
    paint(atlas, 0, settings_y, 288, 176)
    settings_ui = {**DEFAULT_SETTINGS_UI, **content.get("settings_ui", {})}
    for selected, ex in ((False, 336), (True, 372)):
        paper(atlas, ex, settings_y, 32, 32)
        if paper_art:
            for py in range(4, 28):
                for px in range(4, 28):
                    atlas.set_pixel(ex + px, settings_y + py,
                                    paper_art.sheet.pixel(120 + px % 7, 50 + py % 7))
        for py in range(5, 27):
            for px in range(5, 27):
                dx, dy = px - 15.5, py - 15.5
                radius = 10.5 if math.cos(8 * math.atan2(dy, dx)) > 0.1 else 8.0
                if 4.0 ** 2 <= dx * dx + dy * dy <= radius * radius:
                    atlas.set_pixel(ex + px, settings_y + py, SETTINGS_INK)
        if selected:
            for x, y, w, h in ((3, 1, 25, 2), (2, 3, 2, 25),
                               (28, 3, 2, 26), (4, 29, 24, 2)):
                rectangle(atlas, ex + x, settings_y + y, w, h, SETTINGS_INK)
    # Solid native-menu-style arrow, not a low-contrast row-wide highlight.
    for row in range(16):
        width = 11 - abs(7 - row)
        rectangle(atlas, 410, settings_y + row + 1, max(1, width), 1, SETTINGS_INK)

    def label(name, key, *, bold=False, muted=False, prefix=""):
        x, y, width, height, _, _ = SETTINGS_FRAMES[name]
        text = prefix + settings_ui[key]
        tx = x + (width - font.width(text)) // 2 if name not in (
            "SettingsConsole", "SettingsConsoleSelected", "SettingsRepentogon",
            "SettingsRepentogonSelected", "SettingsDailyChallenge",
            "SettingsDailyChallengeSelected", "SettingsGuideRow", "SettingsGuideRowSelected",
            "SettingsTripleBuffer", "SettingsTripleBufferSelected",
            "SettingsFrameGeneration", "SettingsFrameGenerationSelected") else x + 3
        ty = settings_y + y + (height - font.line_height) // 2
        color = MUTED if muted else SETTINGS_INK
        draw_text(atlas, font, text, tx, ty, color)
        if bold:
            draw_text(atlas, font, text, tx, ty, color)

    label("SettingsTooltip", "entry_short", bold=True, prefix="A  ")
    label("SettingsHeader", "header", bold=True)
    for name, key in (("SettingsConsole", "console"), ("SettingsRepentogon", "repentogon"),
                      ("SettingsTripleBuffer", "triple"), ("SettingsFrameGeneration", "generation"),
                      ("SettingsDailyChallenge", "network_mode"), ("SettingsGuideRow", "guide")):
        label(name, key, muted=True)
        label(name + "Selected", key, bold=True)
    for name, key in (("SettingsOn", "on"), ("SettingsOff", "off"),
                      ("SettingsOnline", "online"), ("SettingsOffline", "offline"),
                      ("SettingsView", "view")):
        x, y, width, height, _, _ = SETTINGS_FRAMES[name]
        # Brackets use the same ink as the selection arrow and stay close to the label.
        for bx in (x + 3, x + width - 5):
            rectangle(atlas, bx, settings_y + y + 3, 2, height - 6, SETTINGS_INK)
        for bx in (x + 3, x + width - 9):
            rectangle(atlas, bx, settings_y + y + 3, 6, 2, SETTINGS_INK)
            rectangle(atlas, bx, settings_y + y + height - 5, 6, 2, SETTINGS_INK)
        label(name, key, bold=True)
    for name, key in (("OnSaving", "on_saving"), ("OffSaving", "off_saving"),
                      ("OnReload", "on_reload"), ("OffReload", "off_reload"),
                      ("SaveFailed", "save_failed"), ("Unavailable", "unavailable"),
                      ("ConsoleHelp", "console_help"), ("RepentogonHelp", "repentogon_help"),
                      ("DailyChallengeHelp", "network_help"),
                      ("GuideHelp", "guide_help"),
                      ("Footer", "footer")):
        label("Settings" + name, key, muted=name == "Footer")
    copy = GUIDE_COPY.get(content.get("language"), GUIDE_COPY["en"])
    for index, lines in enumerate(settings_guide_lines(content, font)):
        x = (index % 2) * PAPER_WIDTH
        y = settings_y + GUIDE_TOP + (index // 2) * PAPER_HEIGHT
        paint(atlas, x, y, PAPER_WIDTH, PAPER_HEIGHT)
        header = settings_ui["guide"]
        draw_text(atlas, font, header, x + (PAPER_WIDTH - font.width(header)) // 2, y + 19, SETTINGS_INK)
        for tab_index, tab in enumerate(copy["tabs"]):
            width = font.width(tab)
            left = x + 54 + tab_index * 76 - width // 2
            active = tab_index == index
            draw_text(atlas, font, tab, left, y + 43, RED if active else MUTED)
            if active:
                rectangle(atlas, left, y + 59, width, 1, RED)
        for line, line_y in lines:
            draw_text(atlas, font, line, x + 26, y + line_y, SETTINGS_INK)
        footer = copy["footer"]
        draw_text(atlas, font, footer, x + (PAPER_WIDTH - font.width(footer)) // 2, y + 188, MUTED)
    if max(atlas.width, atlas.height) > 4096:
        raise ValueError("title notice atlas exceeds 4096px")
    pcx, anm2 = encode_pcx(atlas), make_anm2(len(pages), support_y, settings_y, basename)
    return ({"page_count": len(pages), "atlas_width": atlas.width, "atlas_height": atlas.height,
             "rgba_bytes": len(atlas.rgba), "pcx_bytes": len(pcx)}, pcx, anm2)


def write_pair(tree: Path, roots: list[str], basename: str, pcx: bytes, anm2: bytes) -> list[str]:
    files = []
    for root in roots:
        out = tree / RESOURCE_ROOT / root / "gfx/ui/main menu/isaac-switch"
        out.mkdir(parents=True, exist_ok=True)
        for name, data in [(f"{basename}.pcx", pcx), (f"{basename}.anm2", anm2)]:
            dest = out / name
            dest.write_bytes(data)
            files.append(str(dest))
    return files


def build_assets(tree: Path, header: Path, content: dict, font: Font) -> dict:
    """Legacy single-catalog builder, retained for fixtures and preview scripts."""
    result, pcx, anm2 = render_asset(content, font)
    result["files"] = write_pair(tree, ["resources", "resources.zh"], "nnotice", pcx, anm2)
    write_header(header, content, result["page_count"])
    return {**result, "header": str(header)}


def load_catalogs(content_path: Path, locales_path: Path | None = None) -> dict[str, dict]:
    chinese = json.loads(content_path.read_text(encoding="utf-8"))
    translations = json.loads((locales_path or Path(__file__).with_name("title_notice_locales.json")).read_text(encoding="utf-8"))
    if set(translations) != set(LANGUAGES) - {"zh"}:
        raise ValueError("notice catalogs must contain exactly en/de/es/fr/jp/kr/ru plus Chinese source")
    structure = [(s.get("kind", "body"), s.get("page_break_before", False), len(s["paragraphs"]))
                 for s in chinese["sections"]]
    catalogs = {}
    for language in LANGUAGES:
        content = dict(chinese if language == "zh" else translations[language])
        content["version"] = chinese["version"]
        content["language"] = language
        content["settings_ui"] = dict(SETTINGS_UI[language])
        if [(s.get("kind", "body"), s.get("page_break_before", False), len(s["paragraphs"]))
                for s in content["sections"]] != structure:
            raise ValueError(f"notice {language} semantic sections differ from Chinese source")
        if set(content.get("ui", {})) != set(DEFAULT_UI):
            raise ValueError(f"notice {language} must translate every UI label")
        if set(content["settings_ui"]) != set(DEFAULT_SETTINGS_UI):
            raise ValueError(f"settings {language} must provide every baked UI label")
        if bool(content.get("support")) != bool(chinese.get("support")):
            raise ValueError(f"notice {language} must translate the support page")
        if content.get("support") and content["support"]["github"] != chinese["support"]["github"]:
            raise ValueError(f"notice {language} must use the same GitHub repository")
        catalogs[language] = content
    return catalogs


def write_localized_header(header: Path, catalogs: dict, results: dict, manifest: bytes | None = None) -> None:
    rows = "".join(f'    {{"{code}", {results[code]["page_count"]}, "gfx/ui/main menu/isaac-switch/nnotice_{code}.anm2"}},\n'
                   for code in LANGUAGES)
    views = "".join(f'    {{kLocaleAssetsStorage[{i}].language, kLocaleAssetsStorage[{i}].pageCount, '
                    f'kLocaleAssetsStorage[{i}].assetPath}},\n' for i in range(len(LANGUAGES)))
    integrity = "// Metadata only: no integrity root; unsuitable for production compilation.\n"
    if manifest is not None:
        digest = ", ".join(f"0x{v:02x}" for v in hashlib.sha256(manifest).digest())
        integrity = (f'inline constexpr char kIntegrityManifestPath[] = "{MANIFEST_PATH}";\n'
                     f'inline constexpr std::array<std::uint8_t, 32> kIntegrityManifestDigest = {{{digest}}};\n'
                     'inline constexpr unsigned kIntegrityEntryCount = 30;\n')
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_text("// Generated by tools/build_title_notice.py; do not edit.\n#pragma once\n"
                      "#include <array>\n#include <cstdint>\n"
                      "namespace isaac::runtime::notice {\n" + integrity +
                      "struct LocaleAssets { const char* language; unsigned pageCount; const char* assetPath; };\n"
                      "// Pointer-free production policy; remains in the protected read-only range.\n"
                      "struct StoredLocaleAssets { char language[3]; unsigned pageCount; char assetPath[64]; };\n"
                      f"inline constexpr char kVersion[] = {json.dumps(catalogs['zh']['version'])};\n"
                      f"inline constexpr StoredLocaleAssets kLocaleAssetsStorage[8] = {{\n{rows}}};\n"
                      "// Preserve the metadata view for existing generated-header consumers.\n"
                      f"inline constexpr LocaleAssets kLocaleAssets[8] = {{\n{views}}};\n"
                      "inline constexpr unsigned kLocaleCount = 8;\n"
                      f"inline constexpr unsigned kPageCount = {results['zh']['page_count']};\n"
                      'inline constexpr char kAssetPath[] = "gfx/ui/main menu/isaac-switch/nnotice_zh.anm2";\n'
                      "inline constexpr float kPaperWidth = 336.F;\n"
                      "inline constexpr float kPaperHeight = 216.F;\n}\n", encoding="utf-8")


def build_localized_assets(tree: Path, header: Path, catalogs: dict, font: Font, *,
                           header_only: bool = False, paper_art: PaperArt | None = None) -> dict:
    """Build each locale once, sharing the decoded original font bitmap."""
    if tuple(catalogs) != LANGUAGES:
        raise ValueError("notice catalog order must be en/de/es/fr/jp/kr/ru/zh")
    if not header_only and paper_art is None:
        raise ValueError("localized notice builds require the original game paper art")
    results = {}
    for code, content in catalogs.items():
        if header_only:
            validate_labels(content, font)
            results[code] = {"page_count": len(paginate(content, font))}
        else:
            result, pcx, anm2 = render_asset(content, font, f"nnotice_{code}", paper_art)
            roots = ["resources"] + ([f"resources.{code}"] if code != "en" else [])
            result["files"] = write_pair(tree, roots, f"nnotice_{code}", pcx, anm2)
            results[code] = result
    manifest, manifest_path = (None, None)
    if not header_only:
        manifest, manifest_path = write_manifest(tree, [p for r in results.values() for p in r["files"]], catalogs["zh"]["version"])
    write_localized_header(header, catalogs, results, manifest)
    return {"version": catalogs["zh"]["version"], "locales": results, "header": str(header), "header_only": header_only,
            "manifest": manifest_path, "manifest_sha256": hashlib.sha256(manifest).hexdigest() if manifest else None}


def write_header(header: Path, content: dict, page_count: int) -> None:
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_text("// Generated by tools/build_title_notice.py; do not edit.\n#pragma once\n"
                      "namespace isaac::runtime::notice {\n"
                      f"inline constexpr char kVersion[] = {json.dumps(content['version'])};\n"
                      f"inline constexpr unsigned kPageCount = {page_count};\n"
                      f"inline constexpr char kAssetPath[] = {json.dumps(ASSET_PATH)};\n"
                      "inline constexpr float kPaperWidth = 336.F;\n"
                      "inline constexpr float kPaperHeight = 216.F;\n}\n", encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tree", required=True, type=Path)
    parser.add_argument("--header", required=True, type=Path)
    parser.add_argument("--dump-root", default="auto")
    parser.add_argument("--content", type=Path, default=Path(__file__).with_name("title_notice_content.json"))
    parser.add_argument("--locales", type=Path, default=Path(__file__).with_name("title_notice_locales.json"))
    parser.add_argument("--header-only", action="store_true", help="write metadata-only constants without an integrity root (not suitable for production)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--prepare-cache", type=Path, help="render once to cache and pin its manifest in the precompile header")
    mode.add_argument("--install-cache", type=Path, help="verify cache against the precompile header, then install exact bytes")
    args = parser.parse_args()
    if args.header_only and (args.prepare_cache or args.install_cache):
        parser.error("metadata-only headers cannot prepare/install an integrity cache")
    if args.install_cache:
        try:
            result = install_cached_assets(args.install_cache, args.tree, args.header)
        except (ValueError, OSError) as exc:
            parser.exit(1, f"title notice cache install failed: {exc}\n")
        print(json.dumps(result, indent=2))
        return
    dump = discover_dump_root() if args.dump_root == "auto" else args.dump_root
    if not dump:
        parser.error("game dump not found; provide --dump-root")
    try:
        catalogs = load_catalogs(args.content, args.locales)
        font = load_font(Path(dump) / "rp_patch/resources/font/cjk/lanapixel.fnt", bitmap=not args.header_only)
        paper_art = None if args.header_only else load_paper_art(Path(dump))
        result = build_localized_assets(args.prepare_cache or args.tree, args.header, catalogs, font,
                                        header_only=args.header_only, paper_art=paper_art)
    except (ValueError, OSError, KeyError) as exc:
        parser.exit(1, f"title notice build failed: {exc}\n")
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
