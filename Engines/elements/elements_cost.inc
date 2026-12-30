// ESTIMATES (COST.md), us per voice per 64-frame 44.1 kHz block on the A9
const e16_cost kModelCost[4] = { {55,100}, {40,75}, {90,135}, {20,35} };         // MODAL, STRING, STRINGS, BODY
const e16_cost kSharedCost = {25,45};                                   // the room (only while SPACE is over half)
