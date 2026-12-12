file(MAKE_DIRECTORY "${OUTPUT}")
execute_process(
  COMMAND "${PULSE}" --headless --quiet --duration 1 --interval 200 --history 1
          --csv "${OUTPUT}/samples.csv" --report "${OUTPUT}/report.md" --record-processes
  RESULT_VARIABLE status ERROR_VARIABLE message TIMEOUT 10
)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "Recording failed (${status}): ${message}")
endif()
file(READ "${OUTPUT}/samples.csv" csv)
file(READ "${OUTPUT}/report.md" report)
if(NOT csv MATCHES "timestamp_unix_ms,sequence,category,entity,metric,value,unit" OR
   NOT csv MATCHES ",2,system,all,collection_time," OR NOT csv MATCHES ",process,")
  message(FATAL_ERROR "CSV did not contain multiple samples and per-process rows")
endif()
if(NOT report MATCHES "# Pulse performance report" OR NOT report MATCHES "CPU busy")
  message(FATAL_ERROR "Missing summary in the performance report")
endif()
