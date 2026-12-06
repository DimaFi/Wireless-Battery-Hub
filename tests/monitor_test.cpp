#include "../src/monitoring/model.h"
#include "../src/notifications/notifications.h"
#include "../src/settings/settings.h"
#include <cassert>

namespace {
DeviceStatus Device(const wchar_t* key, int percent) {
    DeviceStatus d;
    d.key = key;
    d.name = L"Mouse";
    d.kind = DeviceKind::Mouse;
    d.percent = percent;
    return d;
}

void History() {
    ReadingHistory receiver;
    receiver.Apply({Device(L"a", 38), Device(L"b", 65)}, 100, true);
    auto asleep = Device(L"a", -1);
    asleep.asleep = true;
    receiver.Apply({asleep, Device(L"b", 66)}, 200, true);
    assert(receiver.items().size() == 2);
    assert(receiver.items()[0].availability == Availability::Sleeping);
    assert(receiver.items()[0].stale && receiver.items()[0].device.percent == 38);
    assert(receiver.items()[0].lastReading == 100);
    receiver.Apply({}, 300, true);
    assert(receiver.items()[0].availability == Availability::Unavailable);
    receiver.Apply({}, 400, false);
    assert(receiver.items()[0].availability == Availability::Disconnected && receiver.items()[0].stale);
    receiver.Apply({Device(L"a", 34)}, 500, true);
    assert(receiver.items()[0].availability == Availability::Current && !receiver.items()[0].stale);
    assert(receiver.items()[0].device.percent == 34);
    auto previous = receiver.items();
    receiver.Apply({Device(L"a", 34)}, 600, true);
    assert(SameReadings(previous, receiver.items()));
    receiver.Apply({}, 900600, false);
    assert(receiver.items().empty());

    auto coarse = Device(L"pad", 55);
    coarse.levelText = L"Medium";
    receiver.Apply({coarse}, 901000, true);
    coarse.levelText.clear();
    coarse.percent = -1;
    receiver.Apply({coarse}, 902000, true);
    assert(receiver.items()[0].stale && receiver.items()[0].device.levelText == L"Medium");
    receiver.Apply({coarse}, 1801000, true);
    assert(!receiver.items()[0].stale && receiver.items()[0].device.levelText.empty());

    ReadingHistory another;
    another.Apply({Device(L"a@" L"other", 0)}, 900, true);
    assert(another.items()[0].device.percent == 0);
    receiver.Apply({Device(L"new", 155)}, 1802000, true);
    assert(receiver.items()[0].device.percent == -1);
}

void Timing() {
    assert(NextPollSeconds(120, 5, 0, 0, false) == 120);
    assert(NextPollSeconds(120, 5, 0, 4, false) == 240);
    assert(NextPollSeconds(120, 5, 0, 8, false) == 480);
    assert(NextPollSeconds(120, 5, 1, 0, false) == 300);
    assert(NextPollSeconds(120, 5, 4, 0, false) == 1800);
    assert(NextPollSeconds(120, 5, 0, 8, true) == 60);
    assert(NextPollSeconds(30, 300, 0, 0, true) == 300);
    assert(NextPollSeconds(120, 5, 0, 0, false) < NextPollSeconds(600, 5, 0, 0, false));
}

void PreferencesAndAlerts() {
    Preferences prefs;
    prefs.interval = 900;
    prefs.display = Display::Widget;
    prefs.language = Language::Russian;
    prefs.theme = Theme::Dark;
    prefs.threshold = 15;
    prefs.monitor = L"\\\\?\\DISPLAY";
    prefs.devices[L"test\\key"] = {L"Мышь \"2\"", true, -2};
    const auto restored = Settings::Decode(Settings::Encode(prefs));
    assert(restored.interval == 900 && restored.display == Display::Widget && restored.language == Language::Russian);
    assert(restored.theme == Theme::Dark && restored.threshold == 15 && restored.monitor == prefs.monitor);
    assert(restored.devices.at(L"test\\key").name == L"Мышь \"2\"");
    assert(restored.devices.at(L"test\\key").hidden && restored.devices.at(L"test\\key").order == -2);
    const auto malformed = Settings::Decode(L"interval 0\nthreshold 9999\nlanguage 99\n");
    assert(malformed.interval == 120 && malformed.threshold == 20 && malformed.language == Language::System);

    LowBatteryAlerts alerts;
    Reading device{Device(L"a", 20), Availability::Current};
    assert(alerts.Update({device}, true, 20).size() == 1);
    assert(alerts.Update({device}, true, 20).empty());
    device.device.percent = 25;
    assert(alerts.Update({device}, true, 20).empty());
    device.device.percent = 15;
    device.stale = true;
    assert(alerts.Update({device}, true, 20).empty());
    device.stale = false;
    device.device.charging = true;
    assert(alerts.Update({device}, true, 20).empty());
    device.device.charging = false;
    assert(alerts.Update({device}, true, 20).size() == 1);
    assert(alerts.Update({device}, false, 20).empty());
}
}

int main() {
    History();
    Timing();
    PreferencesAndAlerts();
}
