<!-- question 1076 -->
1076. **How Windows 95's own KMDF installation is written** (design record 0123, section 9). (a) The 98 family's installation as one macro inserted per system, the record's names shared, each system's preconditions its own; (b) a copy for Windows 95; (c) shared code with a record of Windows 95's own names. **Recommended: (a)**: one code path under one set of checks and harness. **Decided** under the maintainers' standing instruction: (a); delegated.
<!-- question 1077 -->
1077. **The silent spelling of Microsoft's installed pair on Windows 95** (design record 0123, section 9). **Withdrawn**: record 0180, section 3.4, leaves Windows 95 the own KMDF route only (there is no such switch).
<!-- question 1078 -->
1078. **When the route page is shown on Windows 95** (design record 0123, section 9). **Withdrawn**: record 0180, section 3.4, leaves Windows 95 the own KMDF route only (there is no route page).
<!-- question 1079 -->
1079. **The own pair on Microsoft's route** (design record 0123, section 9). **Withdrawn**: record 0180, section 3.4, leaves Windows 95 the own KMDF route only (there is no Microsoft route).
<!-- question 1080 -->
1080. **The destination's check in Windows 95's route switch** (design record 0123, section 9). **Withdrawn**: record 0180, section 3.4, leaves Windows 95 the own KMDF route only (there is no switch; the own images are checked at every installation).
<!-- question 1081 -->
1081. **`Route` = `microsoft` at removal** (design record 0123, section 9). **Withdrawn**: record 0180, section 3.4, leaves Windows 95 the own KMDF route only (the value is an earlier kit's and goes, section 9.3).
<!-- question 1082 -->
1082. **The kit folder for the own KMDF on Windows 95** (design record 0123, section 9). (a) The folder of `StaticVxD`, below a drive's root, printable ASCII, the library's full name within 259 characters; (b) the 98 family's 8.3 rule. **Recommended: (a)**: it is what `WINWDM.386` reads. **Decided** under the maintainers' standing instruction: (a); delegated.
<!-- question 1083 -->
1083. **When a replaced or removed own KMDF build's files go** (design record 0123, section 9.2). (a) Setup never deletes an image itself; it queues it in `WININIT.INI` for the next start, a build that file names (or a file that cannot be read) is refused until the restart, and every run cleans the listed builds whose images are gone and queues again a lost write; (b) marker files that model the boot; (c) deleted at the first run in a later boot told by the clock. **Recommended: (a)**: the running boot's VxD may still open the images, `WININIT.INI` is what the next start carries out and cannot go stale, and a clock cannot tell a restart. **Decided** under the maintainers' standing instruction: (a); delegated.
