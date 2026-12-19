#!/usr/bin/env python3
"""Keep one compile command per C++ module interface source."""

from __future__ import annotations

import argparse
import json
import os
from collections.abc import Iterable
from pathlib import Path


def option_value(arguments: Iterable[str], option: str) -> str | None:
    """Return the value following an MSVC option, ignoring its casing."""
    arguments = list(arguments)
    option = option.casefold()
    for index, argument in enumerate(arguments):
        if argument.casefold() == option:
            if index + 1 == len(arguments):
                raise ValueError(f"missing value after {argument}")
            return arguments[index + 1]
    return None


def canonical_source(entry: dict[str, object]) -> str:
    try:
        directory = entry["directory"]
        source = entry["file"]
    except KeyError as error:
        raise ValueError("compile command is missing directory or file") from error
    if not isinstance(directory, str) or not isinstance(source, str):
        raise ValueError("compile command directory and file must be strings")
    return os.path.normcase(os.path.normpath(os.path.join(directory, source)))


def module_output(entry: dict[str, object]) -> str | None:
    arguments = entry.get("arguments")
    if not isinstance(arguments, list) or not all(isinstance(argument, str) for argument in arguments):
        raise ValueError("compile command arguments must be a string array")
    if not any(argument.casefold() == "/interface" for argument in arguments):
        return None
    output = option_value(arguments, "/ifcOutput")
    if output is None:
        raise ValueError("module interface command has no /ifcOutput")
    return os.path.normcase(os.path.basename(output))


def normalize(database: Path) -> tuple[int, int]:
    with database.open(encoding="utf-8") as file:
        commands = json.load(file)
    if not isinstance(commands, list):
        raise ValueError("compile_commands.json must contain an array")

    retained: list[dict[str, object]] = []
    sources: set[str] = set()
    modules: dict[str, set[str]] = {}
    duplicate_count = 0
    module_count = 0

    for entry in commands:
        if not isinstance(entry, dict):
            raise ValueError("compile_commands.json contains a non-object entry")
        output = module_output(entry)
        if output is None:
            retained.append(entry)
            continue

        source = canonical_source(entry)
        modules.setdefault(output, set()).add(source)
        if source in sources:
            duplicate_count += 1
            continue

        sources.add(source)
        module_count += 1
        retained.append(entry)

    collisions = {
        output: sorted(sources)
        for output, sources in modules.items()
        if len(sources) > 1
    }
    if collisions:
        details = "\n".join(
            f"  {output}:\n" + "\n".join(f"    {source}" for source in sources)
            for output, sources in sorted(collisions.items())
        )
        raise ValueError(
            "different module interface sources produce the same IFC name:\n" + details
        )

    temporary = database.with_suffix(database.suffix + ".tmp")
    with temporary.open("w", encoding="utf-8", newline="\n") as file:
        json.dump(retained, file, ensure_ascii=False, indent=2)
        file.write("\n")
    temporary.replace(database)
    return duplicate_count, module_count


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("database", type=Path, help="path to compile_commands.json")
    arguments = parser.parse_args()

    try:
        duplicate_count, module_count = normalize(arguments.database)
    except (OSError, ValueError, json.JSONDecodeError) as error:
        parser.error(str(error))

    print(
        "[xrgui.gen_cdb] complete: "
        f"{duplicate_count} duplicate interface entries removed; "
        f"{module_count} unique module interfaces"
    )


if __name__ == "__main__":
    main()
