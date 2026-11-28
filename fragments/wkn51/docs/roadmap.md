<!-- question 474 -->
474. **Per-driver NDIS 5.1 reporting on 98 Second Edition, Me and 2000** (design record 0044, section 3.2.1). (a) Keep the 5.0 answer; (b) complete 5.1 for drivers routed through WKN51 and report 5.1 to them on opt-in; (c) report 5.1 system-wide. **Decided** (maintainers: "complete NDIS 5.1 in WKN51 on Windows 98 SE, Me and 2000 (option b): report NDIS 5.1 only to drivers routed through WKN51, while Windows' own NDIS stays 5.0. Behind a user setting, default = report 5.0 (current behaviour unchanged).").

<!-- note to question 463 -->
Question 474 supersedes the packet-size refusal. The pool query remains refused on 98 SE and Me.
<!-- note to question 464 -->
Question 474 supersedes this answer for routed drivers that opt into 5.1.
<!-- note to question 469 -->
Question 474 supersedes this fixed answer with per-driver opt-in.
<!-- note to question 471 -->
Question 474 supersedes the refusal for routed 98 SE and Me miniports.
