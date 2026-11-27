/**
 * @file log_tags.h
 * @brief Fixed console tags. Phase 1 is "detection via console": every line
 *        printed by the app carries one of these tags so it is greppable and,
 *        later, parseable. Never invent a new tag inline; add it here.
 */
#ifndef PG_LOG_TAGS_H
#define PG_LOG_TAGS_H

#define PG_TAG_SYS  "[PG][SYS]"  /* boot, config, model load, lifecycle     */
#define PG_TAG_IR   "[PG][IR ]"  /* PIR motion events, warm-up, arming      */
#define PG_TAG_CAM  "[PG][CAM]"  /* capture start/result, frame size, ms    */
#define PG_TAG_DET  "[PG][DET]"  /* inference start, per-detection lines    */
#define PG_TAG_BUZ  "[PG][BUZ]"  /* buzzer on/off, pattern steps            */
#define PG_TAG_STAT "[PG][STAT]" /* periodic latency/count summaries        */
#define PG_TAG_EXECU "[PG][EXECU]" /* ExecuTorch runtime notices            */

#endif /* PG_LOG_TAGS_H */
