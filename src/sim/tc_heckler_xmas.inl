// What the server says between Christmas Eve and the 26th. Only the wording depends on the date, never the match.

namespace {

// %V the victim, %K whoever had the knife or left the present
constexpr const char* kCarols[] = {
    "%K delivered a present to %V. It was pointy.",
    "%V has been very naughty. %K read the list twice.",
    "Silent night, says %K. %V agrees, permanently.",
    "%V asked for peace and quiet this year. %K delivered both.",
    "%K came down the chimney. %V was standing in front of it.",
    "%V wanted something shiny. %K gave it to them, blade first.",
    "%K carved the turkey. %V was the turkey.",
    "%K gives, %V receives. The spirit of the season.",
    "%V's wish list: 1. Anything but %K. It got lost in the mail.",
    "No receipt, no returns, %V. %K hopes you like the knife.",
    "%V heard sleigh bells. It was %K's collection of dog tags.",
    "Ho, ho, oh. %V meets %K.",
    "%K hung up another decoration. It says %V on it.",
    "%V stood under the mistletoe. %K had other plans.",
    "%V left out milk and cookies. %K came for the dog tags.",
    "%K put %V on ice. It is the season.",
    "%V did not hear the bells. %K does not wear any.",
    "%V has been returned to sender. Postage paid by %K.",
    "%V was the last candle on the wreath. %K blew it out.",
    "The snowman behind %V was %K. It had a knife for a nose.",
    "%K wrapped %V up nicely. The paper will need washing.",
    "Special delivery for %V. %K signed for it, in red.",
    "%V made an angel in the snow. %K helped them to lie down.",
    "One guest less for dinner. %K sends regrets on behalf of %V.",
};
constexpr const char* kCarolsSpy[] = {
    "That was not Santa, %V. That was %K in a borrowed hat.",
    "Secret Santa revealed: %V drew %K, the spy.",
    "%K, the spy: right hat, right coat, wrong presents. %V signed for them.",
    "%V let a stranger in from the cold. It was %K, and it got colder.",
};
constexpr const char* kCarolsCaught[] = {
    "%K unwrapped %V. Inside: a spy.",
    "%K pulled off %V's false beard. Then the rest.",
    "Two Santas in one station. %K asked %V a question about reindeer.",
};
constexpr const char* kCarolsMine[] = {
    "Merry Christmas from %K! Next time look behind the tree.",
    "%K gave you a knife. You did not even have to unwrap it.",
    "You were on the naughty list. %K was right behind you.",
    "Season's greetings from %K. Delivered by hand, to the back.",
    "%K heard you had everything. So they took your dog tags.",
    "%K put you on ice. It is the season.",
    "You did not hear the bells. %K does not wear any.",
};
constexpr const char* kCarolsMineSpy[] = {
    "Your Secret Santa was %K, the spy. Surprise!",
    "Nice hat, you thought. Nice knife, thought %K, the spy.",
};
constexpr const char* kCarolsMineCaught[] = {
    "%K looked under your hat. Cover blown, merry Christmas!",
    "You were the only Santa without a sleigh. %K noticed.",
};
constexpr const char* kCarolsByMe[] = {
    "You delivered a present to %V. It was pointy.",
    "%V has been very naughty. You read the list twice.",
    "Silent night, %V. You made sure of it.",
    "%V jingled once. You jingle all the way home.",
    "You gave, %V received. The spirit of the season.",
    "%V left out milk and cookies. You came for the dog tags.",
    "You put %V on ice. It is the season.",
    "%V was the last candle on the wreath. You blew it out.",
    "%V made an angel in the snow. You helped them to lie down.",
};
constexpr const char* kCarolsByMeSpy[] = {
    "%V let you in from the cold. Terrible idea.",
    "Secret Santa revealed: %V drew you.",
    "Ho, ho, ho, said you. %V should have asked for the password.",
    "You wore their hat and their coat. %V paid for both.",
};
constexpr const char* kCarolsByMeCaught[] = {
    "You unwrapped %V and found a spy. Best present of the night.",
    "You pulled off %V's false beard. Then the rest.",
    "Right hat, wrong reindeer. You saw through %V.",
};
constexpr const char* kCarolsClaymore[] = { // these have a bow on them
    "%V could not wait and opened %K's present early.",
    "The bow was from %K. So was the bang. Sleep well, %V.",
    "%V shook the box to guess what was inside. Love, %K.",
    "FRONT TOWARD %V, said the label. With best wishes from %K.",
    "%K left something under the tree for %V. Some of it is still there.",
    "Batteries were included, %V. Regards, %K.",
    "%V pulled the ribbon. %K had tied it with love.",
};
constexpr const char* kCarolsMineClaymore[] = {
    "You opened %K's present too early. It was a surprise.",
    "The card said FROM %K. It did not say RUN.",
    "The bow was red. So is the wall behind you. Regards, %K.",
};
constexpr const char* kCarolsByMeClaymore[] = {
    "%V opened your present early. No thank you, nothing.",
    "It had a bow on it, %V. Nobody could have known.",
    "%V shook the box. You did write DO NOT SHAKE on it.",
};

} // namespace

const char* WarSimulation::Impl::tc_carol(uint32_t victim, uint32_t killer, uint32_t reader, TcTagKind tags, uint64_t& roll) const {
    using Lines = std::span<const char* const>;
    const bool caught = tags != TcTagKind::Plain, spy = !caught && tc_spy(killer) != nullptr && next_f01(roll) < 0.6f;
    const auto draw = [&](Lines plain, Lines by_spy, Lines of_spy) { return tc_fresh(caught ? of_spy : spy ? by_spy : plain, roll); };
    if (reader == victim) return draw(kCarolsMine, kCarolsMineSpy, kCarolsMineCaught);
    if (reader == killer) return draw(kCarolsByMe, kCarolsByMeSpy, kCarolsByMeCaught);
    return draw(kCarols, kCarolsSpy, kCarolsCaught);
}

// Somebody has found a claymore
void WarSimulation::Impl::tc_unwrapped(uint32_t victim, uint32_t killer) {
    if (!HolidayNow().on || victim == killer || (seat_of(victim) == nullptr && seat_of(killer) == nullptr && heckled_s_ < 6.0f)) return;
    heckled_s_ = 0.0f;
    uint64_t roll = tc_dice(victim, killer);
    tc_tell_both(victim, killer, TcMessageTone::Good, [&](uint32_t reader) -> std::pair<const char*, uint32_t> {
        std::span<const char* const> lines = kCarolsClaymore;
        if (reader == victim) lines = kCarolsMineClaymore;
        else if (reader == killer) lines = kCarolsByMeClaymore;
        return { tc_fresh(lines, roll), 1u };
    });
}
