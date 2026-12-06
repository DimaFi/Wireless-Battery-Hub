// Modified for Wireless Battery Hub, 2026-12-06. Scoped USB/HID polling.
// Vendor drivers claim a product within this physical device before generic fallbacks.
#include "devices.h"
#include "drivers/drivers.h"

std::vector<DeviceStatus> PollHidDevices(const std::vector<HidColl>& collections, DriverCache& cache) {
    PollContext ctx;
    ctx.colls = collections;
    ctx.cache = std::move(cache);
    PollGlorious(ctx);
    PollAula(ctx);       // before Kysona, which shares the 3554 vendor id and would probe it first
    PollDareu(ctx);
    PollDarmoshark(ctx);
    PollAtkKeyboard(ctx);
    PollPulsar(ctx);     // before Kysona, which also scans the 3710 vendor id
    PollAtkBitmouse(ctx);  // before Kysona, which would probe the NK dongle with the wrong protocol
    PollKysona(ctx);
    PollKeychron(ctx);
    PollCherry(ctx);
    PollArbiter(ctx);    // before Lamzu, which shares the 373E vendor id
    PollLamzu(ctx);
    PollEndgame(ctx);
    PollEndgameWe(ctx);
    PollVaxee(ctx);
    PollWlmouse(ctx);
    PollFinalmouse(ctx);
    PollNinjutso(ctx);
    PollSprime(ctx);
    PollRongyuan(ctx);
    PollSonix(ctx);
    PollSemico(ctx);
    PollSonyInzone(ctx);
    PollFractal(ctx);
    PollJabra(ctx);
    PollJbl(ctx);
    PollRog(ctx);
    PollZowie(ctx);
    PollRoyalKludge(ctx);
    PollMchose(ctx);
    PollRapoo(ctx);
    PollAreson(ctx);
    PollMchoseG3(ctx);
    PollMsi(ctx);
    PollMachenike(ctx);  // before Ajazz in PollMiscMice, which shares the L7's 248A vendor id
    PollNiceboy(ctx);    // exact 248A:FA02 match, also before the Ajazz / Delux pollers
    PollMchoseModern(ctx);
    PollMchoseHeadset(ctx);
    PollMiscMice(ctx);
    PollFantech(ctx);
    PollRazerHeadsets(ctx);  // before the generic Razer driver, which shares the vendor id
    PollHyperX(ctx);
    PollLogitechG435(ctx);  // before the HID++ driver, which shares the vendor id
    PollAstro(ctx);
    PollLogitech(ctx);
    PollRazer(ctx);
    PollSteelSeriesElite(ctx);
    PollSteelSeries(ctx);
    PollAudeze(ctx);
    PollNzxt(ctx);
    PollPlantronics(ctx);
    PollCorsair(ctx);
    PollCoolerMaster(ctx);
    PollPlayStation(ctx);
    PollSwitchPro(ctx);
    PollSteamController(ctx);
    PollGameSir(ctx);
    PollFlydigi(ctx);
    PollGameSirCyclone(ctx);
    Poll8BitDo(ctx);
    PollBeitong(ctx);  // before the XInput fallback, which only sees the receiver as wired
    PollMoondrop(ctx);
    PollAlienware(ctx);
    PollGenericHid(ctx);
    cache = std::move(ctx.cache);
    return std::move(ctx.out);
}

std::vector<DeviceStatus> PollSystemGamepads(const std::vector<DeviceStatus>& hidGamepads) {
    PollContext ctx;
    ctx.out = hidGamepads;
    const auto previous = ctx.out.size();
    PollXInput(ctx);
    ctx.out.erase(ctx.out.begin(), ctx.out.begin() + previous);
    return std::move(ctx.out);
}
