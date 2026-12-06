/*
 * Band plan shown at the top of the panorama.
 * Amateur bands (USA): privileges of 47 CFR 97.301 (amended 14 Jan 2026) for General and Amateur Extra;
 * "Extra only" = General licensees may not transmit there (the Advanced class is no longer issued).
 * Use inside the bands: ARRL band plan (data/RTTY, beacons, satellites, repeaters) and the usual FT8
 * frequencies. 60 m: channels 5332/5348/5373/5405 kHz and the 5351.5-5366.5 kHz band (FCC R&O 25-60).
 * Broadcast bands and the other services up to 30 MHz: ITU Radio Regulations Art. 5, Region 2 (main service only).
 *
 * This table is the built-in band plan. The one in use is bandPlanData(): MicronSDR/bandplan.txt
 * in the home folder (written from the built-in one when it is missing), a text file the user
 * edits for the country: the segments ("start end zone colour label | shorter | ...", kHz) and
 * the band buttons ("button ham|bc name start end"). It is read again when it changes (looked
 * at every 2 s).
 */

#ifndef BANDPLAN_H
#define BANDPLAN_H

#include <algorithm>
#include <QVector>
#include <QStringList>
#include <QString>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDateTime>
#include <QElapsedTimer>
#include <QTextStream>
#include <QRegularExpression>
#include <QDebug>

enum BandPlanType
{
    BP_CW,          // amateur CW
    BP_CW_EXTRA,    // amateur CW, Extra only
    BP_PHONE,       // amateur phone / SSB
    BP_PHONE_EXTRA, // amateur phone, Extra only
    BP_DATA,        // amateur data / FT8 / RTTY
    BP_ALL,         // amateur, all modes
    BP_SPECIAL,     // beacons, satellites, remote control, DX window
    BP_FM,          // FM / repeaters
    BP_CHAN,        // 60 m channels and band
    BP_BC,          // broadcast
    BP_OTHER,       // CB, ISM
    BP_TIME,        // standard frequency and time signals
    BP_FIXED,       // fixed / mobile services
    BP_MARITIME,    // maritime mobile
    BP_AERO,        // aeronautical mobile
    BP_NAV,         // radionavigation, beacons
    BP_SCIENCE      // radio astronomy, space research, meteorological aids
};

struct BandPlanEntry
{
    double startHz, endHz;
    BandPlanType type;
    const char *label[5];       // from the longest to the shortest: the longest that fits is shown
};

static const BandPlanEntry BAND_PLAN_BUILTIN[] = {
    { 9000, 14000, BP_NAV, { "Radionavigation", "Radionav", "Nav", "N", 0 } },
    { 14000, 19950, BP_FIXED, { "Fixed/Maritime (VLF naval)", "VLF naval", "VLF", "F", 0 } },
    { 19950, 20050, BP_TIME, { "Std frequency/time 20 kHz", "Time 20k", "T", 0, 0 } },
    { 20050, 59000, BP_FIXED, { "Fixed/Maritime (VLF naval)", "VLF naval", "VLF", "F", 0 } },
    { 59000, 61000, BP_TIME, { "WWVB 60 kHz time signal", "WWVB 60k", "WWVB", "T", 0 } },
    { 61000, 90000, BP_FIXED, { "Fixed/Maritime mobile", "Fixed/Mar", "Fix", "F", 0 } },
    { 90000, 110000, BP_NAV, { "Radionavigation (Loran)", "Loran", "Nav", "N", 0 } },
    { 110000, 135700, BP_FIXED, { "Fixed/Maritime mobile", "Fixed/Mar", "Fix", "F", 0 } },
    { 135700, 137800, BP_ALL, { "2200m Ham - CW/Data", "2200m", "2200", 0, 0 } },
    { 137800, 160000, BP_FIXED, { "Fixed/Maritime mobile", "Fixed/Mar", "Fix", "F", 0 } },
    { 160000, 190000, BP_FIXED, { "Fixed (LowFER 160-190)", "Fixed", "Fix", "F", 0 } },
    { 190000, 285000, BP_NAV, { "Aeronautical beacons (NDB)", "Aero NDB", "NDB", "N", 0 } },
    { 285000, 325000, BP_NAV, { "Marine/aero radiobeacons", "Beacons", "Bcn", "N", 0 } },
    { 325000, 415000, BP_NAV, { "Aeronautical beacons (NDB)", "Aero NDB", "NDB", "N", 0 } },
    { 415000, 472000, BP_MARITIME, { "Maritime mobile (NAVTEX 490/518)", "Maritime", "Mar", "M", 0 } },
    { 472000, 479000, BP_ALL, { "630m Ham - CW/Data", "630m", "630", 0, 0 } },
    { 479000, 495000, BP_MARITIME, { "Maritime mobile (NAVTEX 490/518)", "Maritime", "Mar", "M", 0 } },
    { 495000, 525000, BP_MARITIME, { "Maritime mobile (500 kHz)", "Maritime", "Mar", "M", 0 } },
    { 525000, 1705000, BP_BC, { "MW Broadcast", "MW BC", "BC", 0, 0 } },
    { 1705000, 1800000, BP_FIXED, { "Fixed/Mobile/Radiolocation", "Fixed/Mob", "Fix", "F", 0 } },
    { 1800000, 1810000, BP_DATA, { "160m Digital", "Digital", "Dig", "D", 0 } },
    { 1810000, 1840000, BP_CW, { "160m CW", "CW", "CW", 0, 0 } },
    { 1840000, 1843000, BP_DATA, { "160m FT8", "FT8", "FT8", "D", 0 } },
    { 1843000, 2000000, BP_PHONE, { "160m SSB/Phone", "SSB/Phone", "SSB", "SSB", 0 } },
    { 2000000, 2065000, BP_FIXED, { "Fixed/Mobile", "Fixed/Mob", "Fix", "F", 0 } },
    { 2065000, 2107000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 2107000, 2170000, BP_FIXED, { "Fixed/Mobile", "Fixed/Mob", "Fix", "F", 0 } },
    { 2170000, 2173500, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 2173500, 2190500, BP_MARITIME, { "Distress & calling 2182 kHz", "2182 distress", "2182", "M", 0 } },
    { 2190500, 2194000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 2194000, 2300000, BP_FIXED, { "Fixed/Mobile", "Fixed/Mob", "Fix", "F", 0 } },
    { 2300000, 2495000, BP_BC, { "120m Broadcast", "120m BC", "BC", 0, 0 } },
    { 2495000, 2505000, BP_TIME, { "WWV 2.5 MHz time signal", "WWV 2.5 MHz", "WWV", "T", 0 } },
    { 2505000, 2850000, BP_FIXED, { "Fixed/Mobile", "Fixed/Mob", "Fix", "F", 0 } },
    { 2850000, 3025000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 3025000, 3155000, BP_AERO, { "Aeronautical mobile (OR, military)", "Aero (OR)", "Aero", "A", 0 } },
    { 3155000, 3200000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 3200000, 3400000, BP_BC, { "90m Broadcast", "90m BC", "BC", 0, 0 } },
    { 3400000, 3500000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 3500000, 3525000, BP_CW_EXTRA, { "80m CW Extra", "CW Extra", "CW Extra", "CW E", 0 } },
    { 3525000, 3570000, BP_CW, { "80m CW", "CW", "CW", 0, 0 } },
    { 3570000, 3600000, BP_DATA, { "80m Data/FT8/RTTY", "Data/FT8/RTTY", "Data/FT8", "Data", "D" } },
    { 3600000, 3800000, BP_PHONE_EXTRA, { "80m Phone Extra", "Phone Extra", "Phone Extra", "SSB E", 0 } },
    { 3800000, 4000000, BP_PHONE, { "80m Phone", "Phone", "SSB", 0, 0 } },
    { 4000000, 4063000, BP_MARITIME, { "Fixed/Maritime mobile", "Fixed/Mar", "Mar", "M", 0 } },
    { 4063000, 4438000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 4438000, 4650000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 4650000, 4700000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 4700000, 4750000, BP_AERO, { "Aeronautical mobile (OR, military)", "Aero (OR)", "Aero", "A", 0 } },
    { 4750000, 4995000, BP_BC, { "60m Broadcast", "60m BC", "BC", 0, 0 } },
    { 4995000, 5005000, BP_TIME, { "WWV 5 MHz time signal", "WWV 5 MHz", "WWV", "T", 0 } },
    { 5005000, 5060000, BP_BC, { "60m Broadcast", "60m BC", "BC", 0, 0 } },
    { 5060000, 5330600, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 5330600, 5333400, BP_CHAN, { "60m ch 5332", "ch 5332", "5332", "ch", 0 } },
    { 5333400, 5346600, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 5346600, 5349400, BP_CHAN, { "60m ch 5348", "ch 5348", "5348", "ch", 0 } },
    { 5349400, 5351500, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 5351500, 5366500, BP_CHAN, { "60m 5351.5-5366.5 all modes (9.15 W ERP)", "60m all modes 9 W", "60m 9 W", "60m", "60" } },
    { 5366500, 5371600, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 5371600, 5374400, BP_CHAN, { "60m ch 5373", "ch 5373", "5373", "ch", 0 } },
    { 5374400, 5403600, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 5403600, 5406400, BP_CHAN, { "60m ch 5405", "ch 5405", "5405", "ch", 0 } },
    { 5406400, 5450000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 5450000, 5680000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 5680000, 5730000, BP_AERO, { "Aeronautical mobile (OR, military)", "Aero (OR)", "Aero", "A", 0 } },
    { 5730000, 5900000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 5900000, 6200000, BP_BC, { "49m Broadcast", "49m BC", "BC", 0, 0 } },
    { 6200000, 6525000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 6525000, 6685000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 6685000, 6765000, BP_AERO, { "Aeronautical mobile (OR, military)", "Aero (OR)", "Aero", "A", 0 } },
    { 6765000, 6795000, BP_OTHER, { "ISM 6.78 MHz", "ISM", "I", 0, 0 } },
    { 6795000, 7000000, BP_FIXED, { "Fixed/Mobile", "Fixed/Mob", "Fix", "F", 0 } },
    { 7000000, 7025000, BP_CW_EXTRA, { "40m CW Extra", "CW Extra", "CW Extra", "CW E", 0 } },
    { 7025000, 7070000, BP_CW, { "40m CW", "CW", "CW", 0, 0 } },
    { 7070000, 7125000, BP_DATA, { "40m Data/FT8/RTTY", "Data/FT8/RTTY", "Data/FT8", "Data", "D" } },
    { 7125000, 7175000, BP_PHONE_EXTRA, { "40m Phone Extra", "Phone Extra", "Phone Extra", "SSB E", 0 } },
    { 7175000, 7300000, BP_PHONE, { "40m Phone", "Phone", "SSB", 0, 0 } },
    { 7300000, 7450000, BP_BC, { "41m Broadcast", "41m BC", "BC", 0, 0 } },
    { 7450000, 8100000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 8100000, 8195000, BP_MARITIME, { "Fixed/Maritime mobile", "Fixed/Mar", "Mar", "M", 0 } },
    { 8195000, 8815000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 8815000, 8965000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 8965000, 9040000, BP_AERO, { "Aeronautical mobile (OR, military)", "Aero (OR)", "Aero", "A", 0 } },
    { 9040000, 9400000, BP_FIXED, { "Fixed", "Fix", "F", 0, 0 } },
    { 9400000, 9900000, BP_BC, { "31m Broadcast", "31m BC", "BC", 0, 0 } },
    { 9900000, 9995000, BP_FIXED, { "Fixed", "Fix", "F", 0, 0 } },
    { 9995000, 10005000, BP_TIME, { "WWV 10 MHz time signal", "WWV 10 MHz", "WWV", "T", 0 } },
    { 10005000, 10100000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 10100000, 10130000, BP_CW, { "30m CW (200 W)", "CW (200 W)", "CW", 0, 0 } },
    { 10130000, 10150000, BP_DATA, { "30m Data/FT8 (200 W)", "Data/FT8 (200 W)", "Data/FT8", "Data", "D" } },
    { 10150000, 11175000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 11175000, 11275000, BP_AERO, { "Aeronautical mobile (OR, military)", "Aero (OR)", "Aero", "A", 0 } },
    { 11275000, 11400000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 11400000, 11600000, BP_FIXED, { "Fixed", "Fix", "F", 0, 0 } },
    { 11600000, 12100000, BP_BC, { "25m Broadcast", "25m BC", "BC", 0, 0 } },
    { 12100000, 12230000, BP_FIXED, { "Fixed", "Fix", "F", 0, 0 } },
    { 12230000, 13200000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 13200000, 13260000, BP_AERO, { "Aeronautical mobile (OR, military)", "Aero (OR)", "Aero", "A", 0 } },
    { 13260000, 13360000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 13360000, 13410000, BP_SCIENCE, { "Fixed/Radio astronomy", "Radio astronomy", "RA", "R", 0 } },
    { 13410000, 13553000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 13553000, 13567000, BP_OTHER, { "ISM 13.56 MHz", "ISM", "I", 0, 0 } },
    { 13567000, 13570000, BP_FIXED, { "Fixed/Mobile", "Fixed/Mob", "Fix", "F", 0 } },
    { 13570000, 13870000, BP_BC, { "22m Broadcast", "22m BC", "BC", 0, 0 } },
    { 13870000, 14000000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 14000000, 14025000, BP_CW_EXTRA, { "20m CW Extra", "CW Extra", "CW Extra", "CW E", 0 } },
    { 14025000, 14070000, BP_CW, { "20m CW", "CW", "CW", 0, 0 } },
    { 14070000, 14099500, BP_DATA, { "20m Data/FT8/RTTY", "Data/FT8/RTTY", "Data/FT8", "Data", "D" } },
    { 14099500, 14100500, BP_SPECIAL, { "20m NCDXF beacons", "NCDXF beacons", "Beacons", "B", 0 } },
    { 14100500, 14112000, BP_DATA, { "20m Data/Packet", "Data/Packet", "Data", "D", 0 } },
    { 14112000, 14150000, BP_CW, { "20m CW", "CW", "CW", 0, 0 } },
    { 14150000, 14225000, BP_PHONE_EXTRA, { "20m Phone Extra", "Phone Extra", "Phone Extra", "SSB E", 0 } },
    { 14225000, 14350000, BP_PHONE, { "20m Phone", "Phone", "SSB", 0, 0 } },
    { 14350000, 14995000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 14995000, 15005000, BP_TIME, { "WWV 15 MHz time signal", "WWV 15 MHz", "WWV", "T", 0 } },
    { 15005000, 15100000, BP_AERO, { "Aeronautical mobile (OR, military)", "Aero (OR)", "Aero", "A", 0 } },
    { 15100000, 15800000, BP_BC, { "19m Broadcast", "19m BC", "BC", 0, 0 } },
    { 15800000, 16360000, BP_FIXED, { "Fixed", "Fix", "F", 0, 0 } },
    { 16360000, 17410000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 17410000, 17480000, BP_FIXED, { "Fixed", "Fix", "F", 0, 0 } },
    { 17480000, 17900000, BP_BC, { "16m Broadcast", "16m BC", "BC", 0, 0 } },
    { 17900000, 17970000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 17970000, 18030000, BP_AERO, { "Aeronautical mobile (OR, military)", "Aero (OR)", "Aero", "A", 0 } },
    { 18030000, 18068000, BP_FIXED, { "Fixed/Space research", "Fixed", "Fix", "F", 0 } },
    { 18068000, 18100000, BP_CW, { "17m CW", "CW", "CW", 0, 0 } },
    { 18100000, 18110000, BP_DATA, { "17m Data/FT8/RTTY", "Data/FT8/RTTY", "Data/FT8", "Data", "D" } },
    { 18110000, 18168000, BP_PHONE, { "17m Phone", "Phone", "SSB", 0, 0 } },
    { 18168000, 18780000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 18780000, 18900000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 18900000, 19020000, BP_BC, { "15m Broadcast", "15m BC", "BC", 0, 0 } },
    { 19020000, 19680000, BP_FIXED, { "Fixed", "Fix", "F", 0, 0 } },
    { 19680000, 19800000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 19800000, 19995000, BP_FIXED, { "Fixed", "Fix", "F", 0, 0 } },
    { 19995000, 20005000, BP_TIME, { "WWV 20 MHz time signal", "WWV 20 MHz", "WWV", "T", 0 } },
    { 20005000, 21000000, BP_FIXED, { "Fixed/Mobile", "Fixed/Mob", "Fix", "F", 0 } },
    { 21000000, 21025000, BP_CW_EXTRA, { "15m CW Extra", "CW Extra", "CW Extra", "CW E", 0 } },
    { 21025000, 21070000, BP_CW, { "15m CW", "CW", "CW", 0, 0 } },
    { 21070000, 21110000, BP_DATA, { "15m Data/FT8/RTTY", "Data/FT8/RTTY", "Data/FT8", "Data", "D" } },
    { 21110000, 21200000, BP_CW, { "15m CW", "CW", "CW", 0, 0 } },
    { 21200000, 21275000, BP_PHONE_EXTRA, { "15m Phone Extra", "Phone Extra", "Phone Extra", "SSB E", 0 } },
    { 21275000, 21450000, BP_PHONE, { "15m Phone", "Phone", "SSB", 0, 0 } },
    { 21450000, 21850000, BP_BC, { "13m Broadcast", "13m BC", "BC", 0, 0 } },
    { 21850000, 21870000, BP_SCIENCE, { "Fixed/Radio astronomy", "Radio astronomy", "RA", "R", 0 } },
    { 21870000, 21924000, BP_FIXED, { "Fixed", "Fix", "F", 0, 0 } },
    { 21924000, 22000000, BP_AERO, { "Aeronautical mobile (R)", "Aero (R)", "Aero", "A", 0 } },
    { 22000000, 22855000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 22855000, 23200000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 23200000, 23350000, BP_AERO, { "Fixed/Aero (OR)", "Aero (OR)", "Aero", "A", 0 } },
    { 23350000, 24000000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 24000000, 24890000, BP_FIXED, { "Fixed/Land mobile", "Fixed/Land", "Fix", "F", 0 } },
    { 24890000, 24915000, BP_CW, { "12m CW", "CW", "CW", 0, 0 } },
    { 24915000, 24930000, BP_DATA, { "12m Data/FT8/RTTY", "Data/FT8/RTTY", "Data/FT8", "Data", "D" } },
    { 24930000, 24990000, BP_PHONE, { "12m Phone", "Phone", "SSB", 0, 0 } },
    { 24990000, 24995000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 24995000, 25005000, BP_TIME, { "WWV 25 MHz time signal", "WWV 25 MHz", "WWV", "T", 0 } },
    { 25005000, 25070000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 25070000, 25210000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 25210000, 25550000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 25550000, 25670000, BP_SCIENCE, { "Radio astronomy", "Radio astr", "RA", "R", 0 } },
    { 25670000, 26100000, BP_BC, { "11m Broadcast", "11m BC", "BC", 0, 0 } },
    { 26100000, 26175000, BP_MARITIME, { "Maritime mobile", "Maritime", "Mar", "M", 0 } },
    { 26175000, 26965000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 26965000, 27405000, BP_OTHER, { "CB 11m", "CB", 0, 0, 0 } },
    { 27405000, 27500000, BP_FIXED, { "Fixed/Mobile exc. aero", "Fixed/Mobile", "Fixed/Mob", "Fix", "F" } },
    { 27500000, 28000000, BP_SCIENCE, { "Meteorological aids/Fixed/Mobile", "Met aids", "Met", "R", 0 } },
    { 28000000, 28070000, BP_CW, { "10m CW", "CW", "CW", 0, 0 } },
    { 28070000, 28150000, BP_DATA, { "10m Data/FT8/RTTY", "Data/FT8/RTTY", "Data/FT8", "Data", "D" } },
    { 28150000, 28200000, BP_CW, { "10m CW", "CW", "CW", 0, 0 } },
    { 28200000, 28300000, BP_SPECIAL, { "10m Beacons", "Beacons", "Beacons", "B", 0 } },
    { 28300000, 29300000, BP_PHONE, { "10m Phone", "Phone", "SSB", 0, 0 } },
    { 29300000, 29510000, BP_SPECIAL, { "10m Satellites", "Satellites", "Sat", "S", 0 } },
    { 29510000, 29700000, BP_FM, { "10m FM/Repeaters", "FM/Repeaters", "FM", "FM", 0 } },
    { 29700000, 30005000, BP_FIXED, { "Fixed/Mobile", "Fixed/Mob", "Fix", "F", 0 } },
    { 50000000, 50100000, BP_CW, { "6m CW/Beacons", "CW/Beacons", "CW/Bcn", "CW", 0 } },
    { 50100000, 50300000, BP_PHONE, { "6m SSB/CW", "SSB/CW", "SSB", "SSB", 0 } },
    { 50300000, 50600000, BP_DATA, { "6m All modes/FT8", "All modes/FT8", "All/FT8", "All", 0 } },
    { 50600000, 50800000, BP_DATA, { "6m Non-voice/Data", "Non-voice/Data", "Data", "D", 0 } },
    { 50800000, 51000000, BP_SPECIAL, { "6m Remote control", "Remote control", "RC", "RC", 0 } },
    { 51000000, 51100000, BP_SPECIAL, { "6m Pacific DX window", "Pacific DX window", "Pacific DX", "DX", 0 } },
    { 51100000, 54000000, BP_FM, { "6m FM/Repeaters", "FM/Repeaters", "FM", "FM", 0 } },
};
static const int BAND_PLAN_BUILTIN_COUNT = sizeof(BAND_PLAN_BUILTIN) / sizeof(BAND_PLAN_BUILTIN[0]);

// the zones of the band plan: the band buttons, the band memories, the band edges, the
// transmission (amateur only) and the CW tone go by them
enum BandPlanZone { BZ_HAM, BZ_BC, BZ_GEN };

// a segment of the band plan in use
struct BandPlanItem
{
    double startHz, endHz;
    int zone;                   // BandPlanZone
    BandPlanType type;          // its colour category (#RRGGBB in the file: BP_OTHER)
    bool hasRgb;                // the colour of the file (else the one of the type and style)
    unsigned char rgb[3];
    QStringList label;          // from the longest to the shortest: the longest that fits is shown
};

// a band button: an amateur band (its button by the name: 160m .. 10m) or a broadcast band
// (the SWL buttons in the order of the file, the name on the button)
struct BandPlanButton
{
    int zone;                   // BZ_HAM or BZ_BC
    QString name;
    double startHz, endHz;
};

struct BandPlanData
{
    QVector<BandPlanItem> seg;
    QVector<BandPlanButton> btn;
};

// the built-in buttons (the edges as the built-in segments give them)
static const struct { int zone; const char *name; double startHz, endHz; } BAND_BUTTONS_BUILTIN[] = {
    { BZ_HAM, "160m", 1800000, 2000000 }, { BZ_HAM, "80m", 3500000, 4000000 },
    { BZ_HAM, "60m", 5330600, 5406400 }, { BZ_HAM, "40m", 7000000, 7300000 },
    { BZ_HAM, "30m", 10100000, 10150000 }, { BZ_HAM, "20m", 14000000, 14350000 },
    { BZ_HAM, "17m", 18068000, 18168000 }, { BZ_HAM, "15m", 21000000, 21450000 },
    { BZ_HAM, "12m", 24890000, 24990000 }, { BZ_HAM, "10m", 28000000, 29700000 },
    { BZ_BC, "MW", 525000, 1705000 }, { BZ_BC, "120M", 2300000, 2495000 },
    { BZ_BC, "90M", 3200000, 3400000 }, { BZ_BC, "61M", 4750000, 5060000 },
    { BZ_BC, "49M", 5900000, 6200000 }, { BZ_BC, "41M", 7300000, 7450000 },
    { BZ_BC, "31M", 9400000, 9900000 }, { BZ_BC, "25M", 11600000, 12100000 },
    { BZ_BC, "22M", 13570000, 13870000 }, { BZ_BC, "19M", 15100000, 15800000 },
    { BZ_BC, "16M", 17480000, 17900000 }, { BZ_BC, "15M", 18900000, 19020000 },
    { BZ_BC, "13M", 21450000, 21850000 }, { BZ_BC, "11M", 25670000, 26100000 } };

// the colour categories of bandplan.txt, in the order of BandPlanType; the zones
static const char *const BAND_PLAN_NAMES[] = { "cw", "cw-extra", "phone", "phone-extra", "data", "all", "special",
    "fm", "chan", "bc", "other", "time", "fixed", "maritime", "aero", "nav", "science" };
static const char *const BAND_PLAN_ZONES[] = { "ham", "bc", "gen" };

inline int bandPlanZoneOfType(int type)
{
    return type <= BP_CHAN ? BZ_HAM : (type == BP_BC ? BZ_BC : BZ_GEN);
}

inline QString bandPlanFile()
{
    return QDir::homePath() + "/MicronSDR/bandplan.txt";
}

// the built-in band plan as bandplan.txt
inline QString bandPlanBuiltinText()
{
    QString t =
        "# Band plan of MicronSDR and the micron-server web client. Edit it for your country.\n"
        "#\n"
        "# SEGMENTS - the strip at the top of the panorama, one line per segment:\n"
        "#     start  end  zone  colour  label\n"
        "#   start, end   kHz (decimals allowed: 5330.6)\n"
        "#   zone         ham - an amateur segment: transmission allowed, the CW tone, an amateur band\n"
        "#                bc  - a broadcast segment\n"
        "#                gen - everything else (GEN)\n"
        "#   colour       a colour category (its colour follows the band plan style of the panorama):\n"
        "#                  cw  cw-extra  phone  phone-extra  data  all  special  fm  chan\n"
        "#                  bc  other  time  fixed  maritime  aero  nav  science\n"
        "#                or #RRGGBB\n"
        "#   label        the text in the strip; shorter versions after \"|\" are shown when the long one\n"
        "#                does not fit:   160m CW | CW | C\n"
        "#\n"
        "# BUTTONS - the band buttons and their bands (the band memories, the edges of a band):\n"
        "#     button  ham  name  start  end     the amateur band buttons: 160m 80m 60m 40m 30m 20m 17m\n"
        "#                                       15m 12m 10m (a button not listed: no band)\n"
        "#     button  bc   name  start  end     the broadcast (SWL) buttons in this order, up to 14;\n"
        "#                                       the name is shown on the button\n"
        "#   Frequencies outside the buttons are GEN (one more band with its own memory).\n"
        "#\n"
        "# Lines starting with # and empty lines are ignored. Segments should not overlap.\n"
        "# Default: USA (47 CFR 97.301, ARRL band plan, the usual FT8 frequencies); the other services:\n"
        "# ITU Radio Regulations Art. 5, Region 2.\n";
    auto khz = [](double hz) { return QString::number(hz / 1000.0, 'f', 3).remove(QRegularExpression("\\.?0+$")); };
    t += "\n# button  zone  name   start    end\n";
    for(const auto &b : BAND_BUTTONS_BUILTIN)
        t += QString("button  ") + QString::fromLatin1(BAND_PLAN_ZONES[b.zone]).leftJustified(6) +
             QString::fromLatin1(b.name).leftJustified(7) + khz(b.startHz).leftJustified(9) + khz(b.endHz) + "\n";
    t += "\n# start  end        zone  colour       label\n";
    for(int i = 0; i < BAND_PLAN_BUILTIN_COUNT; i++)
    {
        const BandPlanEntry &e = BAND_PLAN_BUILTIN[i];
        QStringList l;
        for(int k = 0; k < 5 && e.label[k]; k++)
            l << QString::fromLatin1(e.label[k]);
        t += khz(e.startHz).leftJustified(9) + khz(e.endHz).leftJustified(11) +
             QString::fromLatin1(BAND_PLAN_ZONES[bandPlanZoneOfType(e.type)]).leftJustified(6) +
             QString::fromLatin1(BAND_PLAN_NAMES[e.type]).leftJustified(13) + l.join(" | ") + "\n";
    }
    return t;
}

// bandplan.txt -> the segments (sorted) and the buttons; a line "start end colour label" (no
// zone: the zone of the colour category) is taken too
inline BandPlanData parseBandPlan(const QString &text)
{
    BandPlanData d;
    static const QRegularExpression ws("\\s+");
    static const QRegularExpression hex("^#([0-9a-fA-F]{6})$");
    auto zoneOf = [](const QString &z) {
        for(int k = 0; k < 3; k++)
            if(z == QLatin1String(BAND_PLAN_ZONES[k]))
                return k;
        return -1;
    };
    for(const QString &raw : text.split('\n'))
    {
        const QString line = raw.trimmed();
        if(line.isEmpty() || line.startsWith('#'))
            continue;
        QStringList w = line.split(ws);
        if(w[0].toLower() == "button")
        {
            // button zone name start end
            if(w.size() < 5)
                continue;
            BandPlanButton b;
            b.zone = zoneOf(w[1].toLower());
            b.name = w[2];
            b.startHz = qRound64(w[3].toDouble() * 1000.0);
            b.endHz = qRound64(w[4].toDouble() * 1000.0);
            if((b.zone == BZ_HAM || b.zone == BZ_BC) && b.endHz > b.startHz)
                d.btn.push_back(b);
            continue;
        }
        if(w.size() < 3)
            continue;
        BandPlanItem it;
        bool ok1, ok2;
        it.startHz = qRound64(w[0].toDouble(&ok1) * 1000.0);
        it.endHz = qRound64(w[1].toDouble(&ok2) * 1000.0);
        if(!ok1 || !ok2 || !(it.endHz > it.startHz))
            continue;
        auto isColour = [&](const QString &c) {
            if(hex.match(c).hasMatch())
                return true;
            for(int k = 0; k <= BP_SCIENCE; k++)
                if(c == QLatin1String(BAND_PLAN_NAMES[k]))
                    return true;
            return false;
        };
        int n = 2;
        int zone = zoneOf(w[n].toLower());
        // "bc" is a zone and a colour: a line with no zone has the colour there
        if(zone >= 0 && (w.size() > 3 && isColour(w[3].toLower())))
            n++;
        else if(zone >= 0 && !isColour(w[2].toLower()))
            n++;
        else
            zone = -1;
        if(n >= w.size())
            continue;
        const QString c = w[n++].toLower();
        it.hasRgb = false;
        it.rgb[0] = it.rgb[1] = it.rgb[2] = 0;
        int type = -1;
        for(int k = 0; k <= BP_SCIENCE; k++)
            if(c == QLatin1String(BAND_PLAN_NAMES[k]))
                type = k;
        const QRegularExpressionMatch h = hex.match(c);
        if(h.hasMatch())
        {
            const uint v = h.captured(1).toUInt(0, 16);
            it.hasRgb = true;
            it.rgb[0] = (v >> 16) & 0xFF;
            it.rgb[1] = (v >> 8) & 0xFF;
            it.rgb[2] = v & 0xFF;
            type = BP_OTHER;
        }
        if(type < 0)
            continue;
        it.type = (BandPlanType)type;
        it.zone = zone >= 0 ? zone : bandPlanZoneOfType(type);
        for(const QString &l : QStringList(w.mid(n)).join(' ').split('|'))
            if(!l.trimmed().isEmpty())
                it.label << l.trimmed();
        d.seg.push_back(it);
    }
    std::sort(d.seg.begin(), d.seg.end(), [](const BandPlanItem &a, const BandPlanItem &b) { return a.startHz < b.startHz; });
    return d;
}

// the band plan in use (the GUI thread): bandplan.txt, else the built-in one; the file is
// written from the built-in one when it is missing, and read again when it changes. A file
// with no buttons: the built-in buttons
inline const BandPlanData &bandPlanData()
{
    static BandPlanData plan;
    static QElapsedTimer check;
    static QDateTime fileTime;
    static bool loaded = false;
    if(loaded && check.isValid() && check.elapsed() < 2000)
        return plan;
    check.start();
    const QString path = bandPlanFile();
    QFileInfo fi(path);
    if(!fi.exists())
    {
        QDir().mkpath(fi.absolutePath());
        QFile f(path);
        if(f.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            f.write(bandPlanBuiltinText().toUtf8());
            f.close();
            qDebug().noquote() << "MicronSDR: band plan written:" << path;
        }
        fi.refresh();
    }
    const QDateTime t = fi.exists() ? fi.lastModified() : QDateTime();
    if(loaded && t == fileTime)
        return plan;
    fileTime = t;
    loaded = true;
    BandPlanData p;
    QFile f(path);
    if(f.open(QIODevice::ReadOnly))
        p = parseBandPlan(QString::fromUtf8(f.readAll()));
    const BandPlanData builtin = parseBandPlan(bandPlanBuiltinText());
    if(p.seg.isEmpty())
        p.seg = builtin.seg;
    else
        qDebug().noquote() << "MicronSDR: band plan:" << path << p.seg.size() << "segments," << p.btn.size() << "buttons";
    if(p.btn.isEmpty())
        p.btn = builtin.btn;
    plan = p;
    return plan;
}

inline const QVector<BandPlanItem> &bandPlan()
{
    return bandPlanData().seg;
}

inline const QVector<BandPlanButton> &bandPlanButtons()
{
    return bandPlanData().btn;
}

#endif // BANDPLAN_H
