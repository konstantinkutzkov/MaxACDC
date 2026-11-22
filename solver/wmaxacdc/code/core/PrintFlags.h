#ifndef Minisat_PrintFlags_h
#define Minisat_PrintFlags_h

/* Print the optimal solution in the line start with 'v'. */
#define printFinalSolution

/* For failedLiteralDetection. */
// #define printFailLiteralDetectionData

/* For variable elimination. */
// #define printElimVarsData

/* For clause vivification. */
// #define printVivificationData

/* For clause detabase garbage collection. */
// #define printReduceDBdata

/* For backward subsumption. */
// #define printBackWardSubsumeData

/* For iset. */
// #define printIncompatibilities
// #define printIsetLogs

/* For debugging. */
// #define checkWrongOptValue

/* For lookahead with core unlocking mechanism. */
// #define printLAMLogs

/* For cpuTime analysis. */
// #define analyzeRunRimes

/* Turn off logging in the Log class. */
// #define TURN_OFF_LOG

/* 22 is the maximum int64 to string length plus '\0'. */
#define kLitStrBufferLength 22

/* When total ticks exceed this limit, switch to restricted lookahead phase. */
#define lkSwitchLimit 10000000000ULL

/* These flags below control printing of various debug messages. */
#ifdef printLAMLogs
#define LAM_PRINT(thres, format...)    \
  do {                                 \
    if (thres >= 0) printf("" format); \
  } while (0)
#else
#define LAM_PRINT(thres, format...) \
  do {                              \
  } while (0)
#endif

#ifdef printIsetLogs
#define ISET_PRINT(thres, format...)   \
  do {                                 \
    if (thres >= 0) printf("" format); \
  } while (0)
#else
#define ISET_PRINT(thres, format...) \
  do {                               \
  } while (0)
#endif

#endif  // Minisat_PrintFlags_h
