"""Check the INF converter's 98 SE catalog against the NDIS 5.1 resolver tables.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import ast
from pathlib import Path
import re
import sys
import unittest

SRC = Path(__file__).resolve().parents[1]

# Other A cells can come from ndis51-new.csv, such as NdisDeregisterTdiCallBack.
# Check the reverse mapping for the four cells added by the override rule.
OVERRIDE_ADDITIONS = {
    "NdisIMCopySendPerPacketInfo", "NdisInitializeString",
    "NdisMRegisterUnloadHandler", "NdisMSetTimer",
}

ROUTED_SWITCHES = {"WK51_ROUTE_9X", "WK51_MDL_TRANSLATION"}
IDENTIFIER = r"[A-Za-z_][A-Za-z_0-9]*"
INTEGER_VALUE = re.compile(
    r"[+-]?\s*(?:0x([0-9a-f]+)|(0[0-7]*|[1-9][0-9]*))(?:u(?:ll?)?|ll?u?)?", re.I
)
CONDITION_TOKEN = re.compile(
    rf"defined\b\s*(?:\(\s*({IDENTIFIER})\s*\)|\s+({IDENTIFIER}))"
    rf"|({IDENTIFIER}|0|1|&&|\|\||!|[()])|\S"
)


def routed_condition(condition, macros):
    def macro_value(spelling):
        seen = set()
        while macros.get(spelling) is not None:
            if spelling in seen:
                raise ValueError(f"Cyclic routed macro alias: {spelling}")
            seen.add(spelling)
            replacement = macros[spelling]
            number = INTEGER_VALUE.fullmatch(replacement)
            if number:
                return bool((number[1] or number[2]).lstrip("0"))
            if not re.fullmatch(IDENTIFIER, replacement):
                raise ValueError(f"Unsupported routed condition: {condition} (value of {spelling})")
            spelling = replacement
        return False

    # Translate only the condition tokens we recognize, then use Python's
    # boolean grammar, whose precedence for these operators matches C.
    operators = {"!": "not", "&&": "and", "||": "or", "(": "(", ")": ")",
                 "0": "False", "1": "True"}
    expression = []
    for token in CONDITION_TOKEN.finditer(condition):
        macro = token[1] or token[2]
        if macro:
            expression.append(str(macro in macros))
        elif token[3] and token[3] != "defined":
            spelling = token[3]
            if spelling in operators:
                expression.append(operators[spelling])
            else:
                expression.append(str(macro_value(spelling)))
        else:
            raise ValueError(f"Unsupported routed condition: {condition}")
    try:
        tree = ast.parse(" ".join(expression), mode="eval")
    except SyntaxError as exc:
        raise ValueError(f"Unsupported routed condition: {condition}") from exc

    def evaluate(node):
        if isinstance(node, ast.Constant) and isinstance(node.value, bool):
            return node.value
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
            return not evaluate(node.operand)
        if isinstance(node, ast.BoolOp):
            values = [evaluate(child) for child in node.values]
            return all(values) if isinstance(node.op, ast.And) else any(values)
        raise ValueError(f"Unsupported routed condition: {condition}")

    return evaluate(tree.body)


def routed_source(source):
    source = re.sub(r"\\\r?\n", "", source)
    source = re.sub(r"""\/\*[\s\S]*?\*/|//[^\n]*|"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'""",
                    lambda match: " " if match[0].startswith("/") else match[0], source)
    macros = dict.fromkeys(ROUTED_SWITCHES, "1")
    branches = []
    active_lines = []
    for line in source.splitlines():
        active = all(selected for selected, _, _ in branches)
        if not line.lstrip().startswith("#"):
            if active:
                active_lines.append(line)
            continue
        directive = re.match(r"\s*#\s*(\w+)\s*(.*)", line)
        if directive is None:
            continue
        kind, condition = directive[1], directive[2].strip()
        if kind == "if":
            selected = routed_condition(condition, macros)
            branches.append((selected, selected, False))
        elif kind in ("ifdef", "ifndef"):
            if not re.fullmatch(IDENTIFIER, condition):
                raise ValueError(f"Invalid routed #{kind}: {line}")
            selected = (condition in macros) != (kind == "ifndef")
            branches.append((selected, selected, False))
        elif kind in ("elif", "else", "endif"):
            if not branches or (kind != "elif" and condition):
                raise ValueError(f"Invalid routed #{kind}: {line}")
            _, taken, saw_else = branches.pop()
            if kind != "endif":
                if saw_else:
                    raise ValueError(f"Unexpected routed #{kind} after #else")
                selected = kind == "else" or routed_condition(condition, macros)
                branches.append((selected and not taken, selected or taken, kind == "else"))
        elif active and kind == "define":
            definition = re.match(IDENTIFIER, condition)
            if definition is None:
                raise ValueError(f"Invalid routed #define: {line}")
            replacement = condition[definition.end():]
            macros[definition[0]] = None if replacement.startswith("(") else replacement.strip()
        elif active and kind == "undef":
            if not re.fullmatch(IDENTIFIER, condition):
                raise ValueError(f"Invalid routed #undef: {line}")
            macros.pop(condition, None)
    if branches:
        raise ValueError("Unclosed routed conditional")
    return "\n".join(active_lines)


def wkn51_table_names(source, table):
    body = re.search(rf"\b{table}\s*\[\s*\]\s*=\s*\{{(.*?)\}}\s*;",
                     source, re.S)
    if body is None:
        raise ValueError(f"Missing routed {table}")
    return set(re.findall(r'\bE\s*\(\s*"([^"]+)"\s*,', body[1]))


def wkn51_resolver_body(source):
    start = re.search(r"\bWk51Resolvers\s*\([^()]*\)\s*\{", source)
    if start is None:
        raise ValueError("Missing routed Wk51Resolvers")
    depth = 1
    tokens = re.compile(r""""(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'|[{}]""")
    for token in tokens.finditer(source, start.end()):
        if token[0] == "{":
            depth += 1
        elif token[0] == "}":
            depth -= 1
            if not depth:
                return source[start.end():token.start()]
    raise ValueError("Unclosed routed Wk51Resolvers body")


class Wkn51CatalogTests(unittest.TestCase):
    def assert_first_routed_resolver(self, source):
        body = wkn51_resolver_body(source)
        # The MDL-only early return writes slot zero directly. The normal
        # resolver list starts at count and grows as each resolver is added.
        fields = re.findall(r"\bresolvers\s*\[\s*count\s*(\+\+)?\s*\]\s*"
                            r"\.\s*(\w+)\s*=\s*([^;]+);", body)
        first = [(increment, field, value.strip()) for increment, field, value in fields[:3]]
        self.assertEqual(first, [("", "Module", '"ndis.sys"'), ("", "Table", "Wk51Overrides"),
                          ("++", "Count", "Wk51OverrideCount")],
                         "Wk51Overrides must be the first routed ndis.sys resolver")

    def assert_available(self, rows, name):
        cell = rows.get(name, "-")
        self.assertNotIn(cell, "-M", f"ndis.sys!{name}: w98se={cell}")

    def assert_adoptions_have_resolvers(self, rows, source):
        names = wkn51_table_names(source, "Wk51Overrides")
        names |= wkn51_table_names(source, "Wk51Supplement")
        names |= wkn51_table_names(source, "Wk51SeSupplement")
        for name in sorted(OVERRIDE_ADDITIONS):
            if rows.get(name) == "A":
                self.assertIn(name, names, f"ndis.sys!{name}: w98se=A has no resolver entry")

    def test_catalog_matches_resolver_tables(self):
        source = routed_source((SRC / "ndis/wkn51.c").read_text(encoding="ascii"))
        self.assert_first_routed_resolver(source)
        overrides = wkn51_table_names(source, "Wk51Overrides")
        self.assertTrue(overrides, "Wk51Overrides contains no parsed names")

        header = (SRC / "qa/infconv/drvnames.h").read_text(encoding="ascii")
        profiles = re.search(r"/\* Columns: ([^\n.]+)\.", header)[1].split()
        modules = re.search(r"\bInfNameModules\[\] = \{\n(.*?)^\};", header, re.S | re.M)[1]
        module_id = re.findall(r'^\s*\{ "([^"]+)", 0x[0-9a-f]+ \},$', modules, re.M).index("ndis.sys")
        catalog = re.search(r"\bInfNameRows\[\] = \{\n(.*?)^\};", header, re.S | re.M)[1]
        ndis_rows = {name: codes for module, name, codes in
                     re.findall(r'^\s*\{ (\d+), "([^"]+)", "([A-Z-]+)" \},$', catalog, re.M)
                     if int(module) == module_id}
        self.assertEqual(ndis_rows["NdisMSetTimer"][profiles.index("w98")], "-")
        se = profiles.index("w98se")
        rows = {name: codes[se] for name, codes in ndis_rows.items()}

        for name in sorted(overrides):
            with self.subTest(name=name):
                self.assert_available(rows, name)
        self.assert_adoptions_have_resolvers(rows, source)

    def test_missing_inactive_or_displaced_first_resolver_fails(self):
        override = ('resolvers[count].Module = "ndis.sys"; '
                    'resolvers[count].Table = Wk51Overrides; '
                    'resolvers[count++].Count = Wk51OverrideCount;')
        other = ('resolvers[count].Module = "ndis.sys"; '
                 'resolvers[count].Table = OtherTable; resolvers[count++].Count = 1;')
        source = """
        unsigned Wk51Resolvers(WKPB_RESOLVER *resolvers)
        {
            unsigned count = 0;
        #ifdef WK51_MDL_TRANSLATION
            if (translateMdls) {
                resolvers[0].Callback = mdlAddress;
                return 1;
            }
        #endif
        #if WK51_ROUTE_9X
            %s
        #endif
            return count;
        }
        """
        self.assert_first_routed_resolver(routed_source(source % (override + "\n" + other)))
        for entries in (other, "#if 0\n" + override + "\n#endif\n" + other,
                        other + "\n" + override,
                        "resolvers[count++].Callback = nativeAddress;\n" + override):
            with self.subTest(entries=entries):
                with self.assertRaisesRegex(AssertionError, "must be the first routed"):
                    self.assert_first_routed_resolver(routed_source(source % entries))

    def test_missing_or_held_cells_fail(self):
        for cell in ("-", "M"):
            with self.subTest(cell=cell):
                with self.assertRaisesRegex(AssertionError,
                                            f"ndis.sys!Example: w98se={cell}"):
                    self.assert_available({"Example": cell}, "Example")
        with self.assertRaisesRegex(AssertionError, "ndis.sys!Example: w98se=-"):
            self.assert_available({}, "Example")

    def test_removed_resolver_entry_fails(self):
        timer = 'E ( "NdisMSetTimer" , setTimer),'
        source = """
        const WKPB_ENTRY Wk51Overrides[] = {
        #if defined(WK51_ROUTE_9X)
            %s
            E /* comment between tokens */ ( "NdisMRegisterUnloadHandler", registerUnload),
        #endif
            /* E("NdisMSetTimer", setTimer), */
            // E("NdisMSetTimer", setTimer),
        };
        const WKPB_ENTRY Wk51Supplement[] = {
            E("NdisInitializeString", initializeString),
        };
        static const WKPB_ENTRY Wk51SeSupplement[] = {
            E("NdisIMCopySendPerPacketInfo", copySendInfo),
        };
        """ % timer
        rows = dict.fromkeys(OVERRIDE_ADDITIONS, "A")
        self.assert_adoptions_have_resolvers(rows, routed_source(source))
        with self.assertRaisesRegex(AssertionError, "ndis.sys!NdisMSetTimer: w98se=A has no resolver entry"):
            self.assert_adoptions_have_resolvers(rows, routed_source(source.replace(timer, "")))

        unload = 'E /* comment between tokens */ ( "NdisMRegisterUnloadHandler", registerUnload),'
        hidden = source.replace(unload, "#ifdef WK51_9X\n" + unload + "\n#endif")
        with self.assertRaisesRegex(AssertionError, "ndis.sys!NdisMRegisterUnloadHandler: w98se=A has no resolver entry"):
            self.assert_adoptions_have_resolvers(rows, routed_source(hidden))


class Wkn51ParserTests(unittest.TestCase):
    def parse_test_table(self, source, table):
        return wkn51_table_names(routed_source(source), table)

    def parsers(self):
        sys.path.insert(0, str(SRC / "installer"))
        try:
            from mkdrvnames import wkn51_table_names as generator_parser
        finally:
            sys.path.pop(0)
        return (self.parse_test_table, generator_parser)

    def test_routed_arms_and_comments(self):
        source = """
        #ifndef WK51_9X
        const WKPB_ENTRY Wk51Overrides[] = {
        #ifdef WK51_9X
            E("Legacy", legacy),
        #else
            E("ElseSelected", selected),
        #endif
        #ifdef WK51_ROUTE_9X
        # ifdef WK51_MDL_TRANSLATION
            E /* comment between tokens */ ("Mdl", mdl),
        # else
            E("MdlElse", mdlElse),
        # endif
        #else
            E("RouteElse", routeElse),
        #endif
        #if WK51_9X || WK51_USBD && WK51_ROUTE_9X
            E("FirstArm", firstArm),
        #elif defined(WK51_ROUTE_9X) && !(WK51_USBD || WK51_WDF || WK51_ADAPTER_DIAG)
            E("ElifSelected", elifSelected),
        #elif WK51_MDL_TRANSLATION
            E("LaterElif", laterElif),
        #else
            E("LastArm", lastArm),
        #endif
        #if WK51_ROUTE_9X /* multiline
           comment */ || WK51_9X && WK51_WDF
            E("Precedence", precedence),
        #endif
        #if 0
        # if WK51_ROUTE_9X
            E("InactiveParent", inactiveParent),
        # endif
        #endif
        /* E("BlockComment", blockComment),
        #if WK51_9X
         */
        // E("LineComment", lineComment),
        };
        #else
        const WKPB_ENTRY Wk51Overrides[] = { E("OtherTable", otherTable) };
        #endif
        """
        for parse in self.parsers():
            with self.subTest(parser=parse.__module__):
                self.assertEqual(parse(source, "Wk51Overrides"),
                                 {"ElseSelected", "Mdl", "ElifSelected", "Precedence"})

    def test_active_macro_changes(self):
        source = """
        #ifdef WK51_ROUTE_9X
        #define WK51_ROUTE_DIAG
        #endif
        const WKPB_ENTRY Wk51Overrides[] = {
        #ifdef WK51_ROUTE_DIAG
            E("Diag", diag),
        #endif
        #if 0
        # ifdef WK51_MDL_TRANSLATION
        #  define INACTIVE 1
        #  undef WK51_ROUTE_DIAG
        # endif
        #endif
        #if defined(WK51_ROUTE_DIAG) && !defined(INACTIVE)
            E("StillDiag", stillDiag),
        #endif
        #undef WK51_ROUTE_DIAG
        #ifndef WK51_ROUTE_DIAG
            E("AfterUndef", afterUndef),
        #endif
        #ifdef WK51_ROUTE_DIAG
            E("Removed", removed),
        #endif
        };
        """
        for parse in self.parsers():
            with self.subTest(parser=parse.__module__):
                self.assertEqual(parse(source, "Wk51Overrides"), {"Diag", "StillDiag", "AfterUndef"})

    def test_object_like_macro_values(self):
        source = """
        #define EMPTY
        #define ZERO 0x0UL
        #define NONZERO 010U
        #define TOKEN enabled
        const WKPB_ENTRY Wk51Overrides[] = {
        #if defined EMPTY && defined(ZERO) && !ZERO && NONZERO && !TOKEN && !UNDEFINED
            E("Values", values),
        #endif
        #undef NONZERO
        #if NONZERO
            E("Removed", removed),
        #elif WK51_MDL_TRANSLATION
        #define NONZERO 2
        #endif
        #if NONZERO
            E("Redefined", redefined),
        #endif
        };
        """
        for parse in self.parsers():
            with self.subTest(parser=parse.__module__):
                self.assertEqual(parse(source, "Wk51Overrides"), {"Values", "Redefined"})

    def test_object_like_macro_aliases(self):
        source = """
        #define ZERO 0
        #define ONE 1
        #define ZERO_ALIAS ZERO
        #define ONE_ALIAS ONE
        #define CHAIN ONE_ALIAS
        #define MISSING_ALIAS MISSING
        const WKPB_ENTRY Wk51Overrides[] = {
        #if ZERO_ALIAS
            E("WrongZero", wrongZero),
        #elif defined(ZERO_ALIAS)
            E("DefinedZero", definedZero),
        #endif
        #if ONE_ALIAS
            E("One", one),
        #endif
        #if MISSING_ALIAS
            E("WrongMissing", wrongMissing),
        #elif CHAIN
            E("Chain", chain),
        #endif
        #undef ONE
        #if !defined(ONE_ALIAS) || ONE_ALIAS || CHAIN
            E("WrongAfterUndef", wrongAfterUndef),
        #else
            E("AfterUndef", afterUndef),
        #endif
        };
        """
        for parse in self.parsers():
            with self.subTest(parser=parse.__module__):
                self.assertEqual(parse(source, "Wk51Overrides"),
                                 {"DefinedZero", "One", "Chain", "AfterUndef"})

    def test_cyclic_macro_aliases_raise(self):
        for replacement in ("FIRST", "SECOND"):
            source = f"""
            #define FIRST {replacement}
            #define SECOND FIRST
            const WKPB_ENTRY Wk51Overrides[] = {{
            #if FIRST
                E("Cycle", cycle),
            #endif
            }};
            """
            for parse in self.parsers():
                with self.subTest(parser=parse.__module__, replacement=replacement):
                    with self.assertRaisesRegex(ValueError, "Cyclic .* macro alias"):
                        parse(source, "Wk51Overrides")

    def test_unsupported_bare_macro_values_raise(self):
        for value in ("", "(0 + 1)"):
            source = f"""
            #define FLAG {value}
            const WKPB_ENTRY Wk51Overrides[] = {{
            #if FLAG
                E("Flag", flag),
            #endif
            }};
            """
            for parse in self.parsers():
                with self.subTest(parser=parse.__module__, value=value):
                    with self.assertRaisesRegex(ValueError, "value of FLAG"):
                        parse(source, "Wk51Overrides")

    def test_invalid_conditions_raise(self):
        for condition in ("WK51_ROUTE_9X ||", "defined(WK51_ROUTE_9X", "WK51_ROUTE_9X == 1",
                          "WK51_ROUTE_9X || WK51_MDL_TRANSLATION()", "WK51_ROUTE_9X & WK51_9X"):
            source = f"""
            const WKPB_ENTRY Wk51Overrides[] = {{
            #ifdef WK51_9X
            #if {condition}
                E("Invalid", invalid),
            #endif
            #endif
            }};
            """
            for parse in self.parsers():
                with self.subTest(parser=parse.__module__, condition=condition):
                    with self.assertRaises(ValueError):
                        parse(source, "Wk51Overrides")


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
