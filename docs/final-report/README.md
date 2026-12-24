# Phase 9 final report

| Deliverable | File |
| --- | --- |
| Final report for submission | [B18_Final_Report.pdf](B18_Final_Report.pdf) |
| Editable LibreOffice Writer source | [B18_Final_Report.odt](B18_Final_Report.odt) |
| Per-case QA results | [ctest-results.tsv](evidence/ctest-results.tsv) |
| Qt benchmark and surge capture readouts | [qt-capture-readouts.txt](evidence/qt-capture-readouts.txt) |

The report describes the implementation at `cd3bdad3b2a7355330ab0a8beadab3b87d0702de`. The application, worker, test, and xv6 contents match the tested M3 correction at `1eea40fdc67010cd01760f67547af0629f4819be`.

## Evidence

- The four panel captures and three algorithm comparison captures are actual Qt widgets from the integrated Registration Window, rendered offscreen with the three compiled workers running. The evidence session exercised both scheduler benchmarks, submitted synthetic student 700001 for courses 101, 102, and 104, and paused and resumed a 100-request surge. The readouts file records the graph values and the observed surge completion.
- The result ledger preserves the measured per-case times from the 39-test M3 QA run. Its test names were checked against the CTest inventory. The report distinguishes those application results from the guest checks and historical full xv6 tests. [Final QA](../../FINAL_QA.md) · [xv6 verification](../../xv6/INTEGRATION.md)
- The integrated throughput figure uses the tracked Phase 7D trial CSV and comparison graph. The separate validation trace is derived from the tracked 1,000-request Phase 7C samples and preserves the recorded pause intervals. The vector originals for the diagrams and validation trace are in [evidence/](evidence/). [Validation metrics](../../VALIDATION_METRICS.md) · [Shared experiment](../../SURGE_INTEGRATION.md)

## Edit and export

Open the ODT in LibreOffice Writer. Its text, tables, internal contents links, and embedded figures can be edited without external image links. The contents page uses fixed page references. Check those references after changes that affect pagination. Export using **File → Export As → Export as PDF**. The supplied PDF uses embedded fonts, tagged structure, and bookmarks.

## Remaining submission steps

Package the tracked project source and xv6 patches in the instructor’s required format. Include the final PDF and retain the editable ODT for the group. Submit the package and PDF through the designated course channel.
