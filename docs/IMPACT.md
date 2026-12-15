# LAST SIGNAL: impact brief (sources for the Devpost story and the film)

Researched 2026-12-14 (IST) by the impact researcher. Each number has a URL next to it.
Labels used below:

- **[primary]**: read in the official document itself (regulator, ministry, investigator or standard).
- **[secondary]**: read in a reputable press or trade report of an official source. We could not open the original.
- **[vendor]**: a manufacturer's own claim.
- **[UNVERIFIED]**: plausible, but we could not confirm it. Do not use it in the film or the Devpost text.
- **[our arithmetic]** and **[our interpretation]**: our own reasoning, not a sourced fact.

Quotes are kept under 15 words.

> **Guardrails for anyone quoting this brief.** LAST SIGNAL is a prototype running on a
> simulated test bench. It would not have prevented any of the accidents below, and nothing
> may say or imply that it would. The accidents explain why onboard protection exists. Our
> claim is narrower: bounded supervision timing and loss-free pulse counting on one
> consolidated computer while other software fails. Do not claim SIL 4 for this build (§5).

---

## 1. Why onboard train protection exists: signals passed at danger and collisions

### 1.1 India

**Balasore (Bahanaga Bazar), Odisha, 2 June 2023**

- Three trains were involved: 12841 Coromandel Express, a goods train and 12864 Bengaluru–Howrah Express. The official inquiry was by the Commissioner of Railway Safety (CRS).
- **Deaths:** sources differ.
  - CRS findings as reported by The Tribune (4 Jul 2023): 290 lives lost. https://www.tribuneindia.com/news/nation/crs-says-signalling-lapse-led-to-balasore-train-accident-that-left-290-dead-522672 [secondary]
  - Wikipedia: 296 deaths and more than 1,200 injured. https://en.wikipedia.org/wiki/2023_Odisha_train_collision [secondary]
  - In public copy, say "nearly 300 people died".
- **CRS finding:** lapses in a signalling-circuit alteration at the North Signal Goomty. The Coromandel Express had a green signal for the main line, but the crossover was set to the loop line. It entered the loop at 128 km/h and hit the stationary goods train (same Tribune report) [secondary].
- **Honesty note [our interpretation]:** Balasore was not a signal passed at danger. The signal showed green because the interlocking wiring was wrong. Onboard protection that trusts the signal aspect would not necessarily have stopped this train. **Do not use Balasore as an example of what LAST SIGNAL prevents.** It may be used only for the broader point that signalling-system failures kill people.

**Kanchanjunga Express, near Rangapani, West Bengal, 17 June 2024**

- A goods train ran into the back of the stationary Kanchanjunga Express.
- **Casualties:** ten people killed, including the goods train's loco pilot, and at least 40 injured. https://www.tribuneindia.com/news/india/signal-failure-among-lapses-to-blame-for-kanchanjunga-train-mishap-probe-640475 (16–17 Jul 2024) [secondary, reporting the CRS report]
- **CRS findings, same source:**
  - "lapses at multiple levels in handling operations, including signal failures".
  - The automatic signalling in the section had failed, and trains were being moved on paper authority.
  - The CRS recorded **208 signals passed at danger between April 2019 and March 2024 in automatic-signalling territory, 12 of which ended in collision.**
  - It recommended treating Kavach automatic train protection as "top priority".
- This is the strongest Indian data point for onboard enforcement, because these were red-signal overruns.

**Kavach (India's national ATP system): latest official status found**

Source: PIB release, 22 Jul 2026, reproducing the Lok Sabha reply of 22 Jul 2026. https://www.pib.gov.in/PressReleasePage.aspx?PRID=2287638&reg=48&lang=2 [primary]. The page blocks WebFetch; read it with curl.

| Item | Value | As of |
|---|---|---|
| Kavach 4.0 commissioned | **2,490 route km** (Delhi–Mumbai, Delhi–Howrah) | 13 Jul 2026 |
| Kavach 3.2 (earlier deployment) | 1,465 route km, South Central Railway | same release |
| Trackside equipment installed | 7,721 route km | Jul 2026 |
| Trackside work in progress | 21,937 route km | Jul 2026 |
| **Locomotives fitted** | **6,045** | Jul 2026 |
| Further installation taken up | 7,435 locomotives + 1,200 EMU/MEMU trains | Jul 2026 |
| Spent so far / 2026-27 allocation | ₹3,874.9 cr (to Jun 2026) / ₹2,066.24 cr | Jul 2026 |
| Kavach required safety certification | "safety certification of highest order (SIL-4)" | same release |

**Network size, for comparison:** about 69,181 route km on 31 Mar 2024 (Wikipedia, citing the Indian Railways Year Book). https://en.wikipedia.org/wiki/Indian_Railways [secondary]

- Kavach 4.0 therefore covers about **3.6 % of route km** [our arithmetic].
- Total locomotive fleet: about 17,700 (Feb 2026 count on Wikipedia) [UNVERIFIED]. Do not quote a percentage of locomotives fitted.

**Later trade-press figure:** 2,633 route km and 6,290 locomotives as of 31 Jul 2026. https://www.railway.supply/indian-railways-kavach-rollout-reaches-2633-route-km/ [secondary]. Use it only with the label "trade press". We found no official winter-session 2026 figure as of 14 Dec 2026.

**Cost of Kavach:** about **₹80 lakh per locomotive** and ₹50 lakh per route km of trackside. Source: PIB backgrounder "Kavach: The Shield of Safety", Dec 2024. https://static.pib.gov.in/WriteReadData/specificdocs/documents/2024/dec/doc20241210468801.pdf [primary]
- ₹80 lakh is about US$95,000 at about ₹84/US$ [our arithmetic, approximate].

### 1.2 Great Britain

- **305 mainline signals passed at danger (SPADs) in 2024-25,** up 6 % on the year before.
  - The series starts at 593 in 1999-00 and fell to a low of 203 in 2020-21.
  - Source: DfT *Rail Trends 2025*, published 9 Dec 2025. https://www.gov.uk/government/statistics/rail-trends-2025/rail-trends-2025 [primary; the data are RSSB's]
- RMT's summary of the ORR/RAIB/RSSB 2024/25 reports gives 306, which may be a revision. https://www.rmt.org.uk/about/health-and-safety/orr-raib-rssb-annual-health-and-safety-reports-202425/ [secondary]. Use 305 with the DfT source.
- On the RSSB SPAD page, 70 % of 125 analysed SPADs were attributed to slip or lapse errors. https://www.rssb.co.uk/about-rssb/key-industry-topics/graphic-insights/signals-passed-at-danger-rssb-graphic-insights [secondary: seen in a search summary only; re-check before quoting]

### 1.3 European Union

- **2,314 SPADs per year on average on EU railways in 2020–2024.** Fewer than a quarter of them passed a danger point.
  - Source: ERA, *Report on Railway Safety and Interoperability in the EU 2026* (June 2026), §A precursors. https://www.era.europa.eu/sites/default/files/2026-06/report%20on%20railway%20safety%20and%20interoperability%20in%20the%20eu%202026.pdf [primary]
- The same report counts more than 1,500 significant railway accidents in the EU-27 in 2024, including 750 fatalities. That figure comes from a search summary of the same PDF [secondary]. Re-check the page before quoting.

### 1.4 United States

**Chatsworth, California, 12 Sep 2008 (NTSB RAR-10/01)**

- 25 killed and 102 injured passengers taken to hospital.
- Probable cause: the Metrolink engineer failed to respond to the red signal because he was texting.
- Contributing cause: the lack of PTC "that would have stopped the Metrolink train short of the red signal".
- Source: https://www.ntsb.gov/investigations/AccidentReports/Reports/RAR1001.pdf [primary]

**Amtrak 188, Philadelphia, 12 May 2015 (NTSB RAR-16/02)**

- The train entered a 50 mph curve at 106 mph. Eight passengers were killed and 185 others were taken to hospitals.
- Probable cause: the engineer's loss of situational awareness.
- The Board adopted the finding that a fully implemented PTC system "would have prevented the accident".
- Source: https://www.ntsb.gov/investigations/AccidentReports/Reports/RAR1602.pdf [primary]

**PTC mandate status**

- The Rail Safety Improvement Act of 2008 followed Chatsworth.
- FRA announced on 29 Dec 2020 that PTC was in operation on all **57,536** required route miles, across 41 railroads subject to the mandate. https://www.railway-technology.com/news/us-implementation-ptc-rail-safety-technology/ [secondary]. The FRA press release is https://railroads.dot.gov/newsroom/press-releases/federal-railroad-administration-announces-landmark-achievement-full; it blocked our download.
- **Framing note:** the US mandate is complete on the required lines. Do not imply that US mainlines lack PTC.

### 1.5 ETCS deployment in Europe

- **ETCS was on 15 % of the European Transport Corridors (EU-27) by the end of 2024.** GSM-R was at 57 %.
  - By the end of 2025, about **22,000 km** of lines had ETCS.
  - The highest national shares are Luxembourg 100 %, Belgium 98 % and Switzerland 96 %.
  - Source: ERA 2026 report (link in §1.3) [primary]
- For history: at the end of 2016 only 4,121 km of ERTMS was in operation, "around 8 % of the core network corridors". European Court of Auditors, Special Report 13/2017, ¶36. https://op.europa.eu/webpub/eca/special-reports/ertms-rail-13-2017/en/ [primary]
- Vehicles: 19 % of about 45,060 vehicles have onboard ETCS. This is from a 2026 trade article citing the third ERTMS Coordinator report; the reference year is not stated. https://www.railwaypro.com/wp/only-19-of-vehicles-are-equipped-with-onboard-etcs-in-the-eu/ [secondary]

**What this means for us [our interpretation]:** worldwide, most trackside and most locomotives still have no modern onboard ATP. The fleets are being retrofitted now, and the onboard unit is a large share of the cost (§2).

---

## 2. Why consolidation matters

**Cost of the onboard unit**

- **ETCS:** the average is about **€300,000 per onboard unit**, "around 15 % of the cost of the whole locomotive". Some cases cost "almost one million euro per on-board unit". Source: ECA Special Report 13/2017, ¶53–54 (link above) [primary]
- **ETCS retrofit:** "in the region of €1m per vehicle" with ETCS + GSM-R and all related subsystems. Railway Gazette, 26 Jul 2022, on OCORA. https://www.railwaygazette.com/in-depth/2022/07/26/signalling-ocora-aims-at-onboard-simplification/ [secondary]
- **ETCS retrofit trend:** rose from €450,000 to €900,000 per vehicle between 2018 and 2022, according to an EC study (EY/Ineco) cited in the railwaypro article above [secondary]
- **Kavach:** about ₹80 lakh per locomotive (§1.1) [primary]

**How many boxes are in the cab**

- The ETCS reference architecture (SUBSET-026 v3.6.0 ch. 2 §2.5.3) separates the onboard into these functions, each with its own interface specification:
  - the European Vital Computer (EVC) / "ETCS On-board" kernel;
  - the DMI;
  - the train interface (TIU/BIU);
  - the balise and loop transmission modules (BTM/LTM);
  - odometry;
  - Euroradio;
  - the juridical recorder;
  - STMs for national systems.
- Source: https://www.era.europa.eu/era-folder/archived-set-specifications-3-etcs-b3-r2-gsm-r-b1 (official listing). We read the text through a university mirror. [primary text]
- How many of these are separate physical boxes on a typical locomotive is **[UNVERIFIED]**. Say "an onboard system built from many separately specified units", not a box count.

**The consolidation trend in rail**

- **OCORA** (Open CCS On-board Reference Architecture), a group of European railways, aims to "separate the hardware from the application software". With RCA it is specifying a Safe Computing Platform. The goal is to host several railway applications, of different safety levels, on common platforms (Railway Gazette, above; RTI note https://www.rti.com/news/rti-specifies-safe-computing-platform-for-future-rail-operations) [secondary]
- **Safe4RAIL** (Shift2Rail project 730830) built a mixed-criticality platform. It hosts train functions up to SIL 4 next to non-critical ones on shared hardware, with temporal and spatial partitioning. https://cordis.europa.eu/project/id/730830 [primary project record]
- **Europe's Rail** demonstrator D36.2 tests an onboard "Modular Platform" for mixed-SIL deployments. https://rail-research.europa.eu/wp-content/uploads/2025/08/D36.2-%E2%80%93-Demonstrator-implementation-phase-1-concluded-and-test-results-consolidated.pdf [primary; seen via search summary]

**The same trend in automotive**

- Older vehicle E/E architectures had "over 100 Electronic Control Units". The industry is consolidating them onto a few central computers that run mixed-criticality software. Mauser et al., arXiv:2506.05822 (2025). https://arxiv.org/abs/2506.05822 [primary; sentence read in the PDF]

**Why this is the LAST SIGNAL story [our interpretation]:** once the vital supervisor shares a computer with a display and an advisory model, the safety question becomes freedom from interference. Can the non-vital software delay the vital loop, or make it lose pulses? That is the property we measure.

---

## 3. Driver Advisory Systems (DAS) and AI

**Field results**

- **Knorr-Bremse LEADER at DB Cargo:**
  - 6.5 % reduction in energy for freight, with 94 % driver acceptance. https://rail.knorr-bremse.com/en/us/portfolio/products-and-systems/digital-solutions/driver-advisory-systems/ [vendor]
  - The technical article claims statistically significant savings "of up to 10% or more". https://rail.knorr-bremse.com/en/us/stories/technical-articles/content-page-leader/ [vendor]
- **LEADER Flow pilot:** six months on a large German freight operator, with average energy saving "10.2 percent, peaking between 20 and 30 percent". busplaner, 9 Oct 2025. https://www.busplaner.de/en/news/energy-efficient-rails-knorr-bremse-launches-digital-driver-assistance-system-leader-flow-121735.html [vendor via trade press]
- **Hitachi DAS:** Tokyo Monorail trial, energy down 16.4 %; Keio 9000 series, 12 % (no year given). https://rd.hitachi.com/_ct/17862172 [vendor]
- **UK tram DAS trial (Connected Places Catapult):** up to 11 % energy reduction without affecting journey times. https://cp.catapult.org.uk/trig-project/promoting-the-utilisation-of-driver-advisory-system-for-energy-saving-system-development-and-trial-test/ [secondary]
- **RTRI (Japan), freight DAS trial:** about 4–14 % savings depending on section and train. https://www.rtri.or.jp/eng/press/nr20240119.html [primary; seen via search summary]

**Safe phrasing for the film:** "Field trials report energy savings of roughly 5 to 16 percent." This range comes from the vendor and trial sources above. Always say "reported".

**LLM and ML DAS research**

- Luo et al., *A Driver Advisory System Based on Large Language Model for High-speed Train*, arXiv:2501.07837 (Jan 2025).
  - It is a fine-tuned LLM with RAG for fault handling.
  - It reports about 10 % better answer accuracy and about 4 % better recall.
  - https://arxiv.org/abs/2501.07837 [primary]
- Our DAS is a small learned model that gives advice only. It is confined by secpol so that it cannot reach the brake. That matches the role DAS plays in industry, where it advises and never commands.

---

## 4. Timing and odometry in ETCS, in plain English

### 4.1 The reaction budgets (SUBSET-041 v3.2.0, 17/12/15)

Source: https://www.era.europa.eu/system/files/2023-01/sos3_index014_-_subset-041_v320.pdf [primary]

**Response times**

| Clause | From | To | Limit |
|---|---|---|---|
| §5.2.1.1 | balise message received | emergency-brake order issued at the train interface | **< 1 s** |
| §5.2.1.6 | radio emergency message received | brake order | **< 1 s** (driver indication < 1.5 s) |
| §5.2.1.13 | min/max safe front end passing an EOA/LOA | emergency-brake order (Trip) | **< 1 s** |

**Accuracy**

| Clause | What | Limit |
|---|---|---|
| §5.3.1.1 | onboard distance measurement | better than **±(5 m + 5 % of distance)** |
| §5.3.1.2 | speed | ±2 km/h below 30 km/h, rising to ±12 km/h at 500 km/h |
| §5.3.1.3 | age of position and speed in a position report | estimated **< 1 s** before sending |

We state the 1 s budget openly. A microsecond OS is not required to meet it.

### 4.2 How the braking curve uses reaction time and odometry error (SUBSET-026-3 v3.6.0)

Read in the v3.6.0 text: http://webpages.iust.ac.ir/sandidzadeh/Courses/Signalling%202/spec3%20ETCS%20baseline%203%20and%20GSM-R%20baseline%201/Index04%20SUBSET-026%20v360/SUBSET-026-3%20v360.pdf. ERA's official listing is the archive page in §2.

**Odometry confidence interval (§3.6.4)**

- The onboard never trusts a single position. It keeps an estimated front end plus a confidence interval.
- The interval includes the odometer's over-reading and under-reading amounts and the location accuracy of the last balise group (§3.6.4.2).
- The interval "increases in relation to the distance travelled" until the next balise resets it (§3.6.4.2.2).
- The **max safe front end** is the estimated position plus the under-reading amount plus the balise location accuracy (§3.6.4.4).

**Reaction time in the curve (§3.13.9.3.2)**

- The EBI supervision limit is placed before the emergency-brake deceleration curve (EBD).
- The gap is the distance the train covers between the intervention and full brake effort. That time is T_traction (traction still on) plus T_berem (brake building up). During it the train is assumed to keep accelerating at the measured rate, and the speed under-reading is added (V_delta0).
- Formula: d_EBI = d_EBD(V_bec) − D_bec (§3.13.9.3.2.10–12).

**Which position is compared (§3.13.10.4.10, Tables 9 and 11)**

- For EOA and SvL targets, the onboard compares the **max safe front end** with these limits.
- The pessimistic position is the one that triggers the brake.

### 4.3 Plain English [our interpretation, built on the clauses above]

1. **The curve assumes the computer reacts within its budget.**
   - The braking curve already uses up distance for the brakes to build up.
   - The software's own reaction (SUBSET-041's < 1 s) has to fit inside the margins that system engineering allows for.
   - At 160 km/h (44.4 m/s), the train covers **0.44 m per 10 ms** and **8.9 m per 200 ms** [our arithmetic].
   - If the supervision loop can be delayed by a display crash or a CPU hog, nobody can state a bound, and the margin has to absorb the worst case. That means a later timetable, longer overlaps, or a wrong assumption.
   - Bounded cycle lateness lets an engineer state a number and leave the margin intact.
2. **The confidence interval bounds sensor error. It does not cover software that drops counts.**
   - The ±(5 m + 5 %) budget covers wheel slip, slide and calibration.
   - A wheel pulse that the software silently never counts makes the odometer under-read. The estimated position falls behind the real train.
   - The max safe front end is only as safe as the assumption that every pulse was counted. Silent loss breaks it from the inside, and the error grows with distance until the next balise.
   - Loss-free pulse capture, with sequence-gap detection so that any loss is *known*, keeps the interval honest.
3. **What LAST SIGNAL measures, in the same terms:**
   - cycle lateness (p50/p99/max), which uses up the reaction budget;
   - pulses emitted vs counted, which tests the confidence-interval assumption;
   - stop position vs signal, which is the outcome.
   - Our supervision model is simplified. Gradients, Kv/Kr factors, release speed and the confidence interval itself are omitted (`docs/SPEC.md` §3). We say so wherever we show curves.

---

## 5. QNX's position in rail

- **QNX OS for Safety 2.2 is certified to EN 50128 SIL 4.**
  - BlackBerry press release, 16 May 2022: "in response to the company's growing rail business". Named customers are sTraffic (Korea) and Infraestruturas de Portugal. https://www.prnewswire.com/news-releases/blackberry-helps-drive-railway-improvements-with-safety-certification-301547270.html [primary; the release says "will be certified"]
  - Confirmation that it was certified: https://www.iotm2mcouncil.org/iot-library/news/connected-transportation-news/blackberry-qnx-wins-highest-rail-safety-certification/ (25 May 2022) [secondary]. Neither source names the assessor.
- **QNX OS for Safety 8.0:** we found **no EN 50128 certificate**. QNX material describes it as pre-certified to IEC 61508 SIL 3 / ISO 26262 ASIL D and as "certifiable" toward EN 50128/EN 50657. Rail solution guide: https://qnx.software/content/dam/qnx-xwalk/pdf/solution-guides/qnx-rail-solution-guide.pdf [vendor; seen via search summary, re-check before quoting]
- **Medha Servo Drives (India)** chose QNX OS for Safety for a CBTC (metro/monorail train control) platform. The platform is "engineered to meet EN50128 SIL 4", on QNX "pre-certified to IEC 61508 SIL3". Business Upturn, 18 Sep 2025. https://www.businessupturn.com/business/blackberry-division-qnx-chosen-to-power-advanced-safety-system-for-indias-urban-rail-network/ [secondary]
- **What we run:** the free non-commercial **QNX SDP 8.0** (QNX Everywhere). It is **not** QNX OS for Safety and has **no** safety certificate.
  - Allowed wording: "built on the same QNX 8.0 microkernel architecture that QNX offers, as its Safety product, to rail customers".
  - **Never** use: "SIL 4", "certified", "certifiable build", "EN 50128 compliant" about our build.

---

## 6. Numbers most likely to decide a judge's view

1. Onboard ATP is still being retrofitted on most networks:
   - Kavach 4.0: 2,490 route km and 6,045 locomotives (Jul 2026, PIB), out of a network of about 69,000 route km.
   - ETCS: 15 % of the EU corridors (ERA 2026).
2. SPADs keep happening: 2,314 a year in the EU (ERA), 305 in GB in 2024-25 (DfT), and 208 in five years in Indian automatic-signalling territory, 12 of which ended in collision (CRS via the press).
3. The onboard unit is expensive: about €300k (ECA 2017), up to €0.9–1M per vehicle for retrofits. This is why consolidating the onboard software matters.
4. The reaction budget is < 1 s (SUBSET-041). Our argument rests on bounded timing and loss-free odometry under interference, not on speed.
5. DAS energy savings of 5–16 % in the field (vendor-reported) make the AI component a real product category.

---

## 7. Five film-ready lines (each verified at the source shown)

1. "Across the EU, trains pass a signal at danger about 2,300 times a year."
   Source: ERA, *Report on Railway Safety and Interoperability in the EU 2026*: 2,314 per year on average, 2020–2024.
2. "In 2008, a driver passed a red signal at Chatsworth. Twenty-five people died."
   Source: NTSB RAR-10/01. The NTSB found PTC would have stopped the train short of the signal.
3. "India has fitted automatic train protection to six thousand locomotives so far."
   Source: PIB / Lok Sabha, 22 Jul 2026: 6,045 locomotives with Kavach.
4. "The European standard gives the onboard computer under one second to brake."
   Source: UNISIG SUBSET-041 v3.2.0 §5.2.1.13, EOA passed to EB order < 1 s.
5. "At 160 kilometres an hour, every ten milliseconds late is forty-four centimetres of track."
   Source: arithmetic, 44.4 m/s × 0.010 s. Show it on screen as a calculation, not as a cited statistic.

**Alternates:**

- "Britain recorded 305 signals passed at danger last year." Source: DfT *Rail Trends 2025*, 2024-25. Say "in 2024-25" if the film is dated.
- "In five years, India's safety commissioner counted 208 red signals overrun, and twelve collisions." Source: CRS Kanchanjunga report as reported by The Tribune. On screen, label it "CRS, via press".
