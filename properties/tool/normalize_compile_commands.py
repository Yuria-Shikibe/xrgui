#!/usr/bin/env python3
"""Keep one compile command per C++ module interface source."""

from __future__ import annotations

import argparse
import json
import os
import tempfile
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


def canonical_path(directory: str, path: str) -> str:
    return os.path.normcase(os.path.normpath(os.path.join(directory, path)))


def canonical_source(entry: dict[str, object]) -> str:
    try:
        directory = entry["directory"]
        source = entry["file"]
    except KeyError as error:
        raise ValueError("compile command is missing directory or file") from error
    if not isinstance(directory, str) or not isinstance(source, str):
        raise ValueError("compile command directory and file must be strings")
    return canonical_path(directory, source)


def module_output(entry: dict[str, object]) -> str | None:
    arguments = entry.get("arguments")
    if not isinstance(arguments, list) or not all(isinstance(argument, str) for argument in arguments):
        raise ValueError("compile command arguments must be a string array")
    if not any(argument.casefold() == "/interface" for argument in arguments):
        return None
    output = option_value(arguments, "/ifcOutput")
    if output is None:
        raise ValueError("module interface command has no /ifcOutput")
    return output


def target_priority(entry: dict[str, object], preferred: Path | None) -> int:
    if preferred is None:
        return 0
    preferred = os.path.normcase(os.path.normpath(str(preferred)))
    preferred_suffix = None
    for marker in (".gens" + os.sep, ".objs" + os.sep):
        if marker in preferred:
            preferred_suffix = preferred.split(marker, 1)[1]
            break
    if preferred_suffix is None:
        return 0
    arguments = entry.get("arguments")
    if not isinstance(arguments, list):
        return 0
    for argument in arguments:
        if not isinstance(argument, str):
            continue
        for marker in (".gens\\", ".objs\\"):
            normalized = os.path.normcase(os.path.normpath(argument))
            if marker in normalized and normalized.split(marker, 1)[1].startswith(preferred_suffix):
                return 1
    return 0


def normalize(database: Path, destination: Path, preferred: Path | None) -> tuple[int, int]:
    with database.open(encoding="utf-8") as file:
        commands = json.load(file)
    if not isinstance(commands, list):
        raise ValueError("compile_commands.json must contain an array")

    retained: list[dict[str, object]] = []
    selected: dict[str, int] = {}
    producers: dict[str, tuple[str, str]] = {}
    producers_by_name: dict[str, set[str]] = {}
    outputs: dict[str, str] = {}
    command_priorities: list[int] = []
    module_sources: set[str] = set()
    modules: dict[str, set[str]] = {}
    duplicate_count = 0

    for entry in commands:
        if not isinstance(entry, dict):
            raise ValueError("compile_commands.json contains a non-object entry")
        source = canonical_source(entry)
        output = module_output(entry)
        if output is None:
            priority = target_priority(entry, preferred)
            if source in selected:
                duplicate_count += 1
                index = selected[source]
                if priority > command_priorities[index]:
                    retained[index] = entry
                    command_priorities[index] = priority
                continue
            selected[source] = len(retained)
            command_priorities.append(priority)
            retained.append(entry)
            continue

        path = canonical_path(entry["directory"], output)
        module_sources.add(source)
        modules.setdefault(os.path.basename(path), set()).add(source)
        outputs[path] = source
        if source in selected:
            duplicate_count += 1
            index = selected[source]
            priority = target_priority(entry, preferred)
            if priority <= command_priorities[index]:
                continue
            retained[index] = entry
            command_priorities[index] = priority
        else:
            selected[source] = len(retained)
            command_priorities.append(target_priority(entry, preferred))
            retained.append(entry)
        producers[source] = entry["directory"], output
        producers_by_name.setdefault(os.path.basename(output), set()).add(source)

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

    # Match actual producer paths, not module names: external references and
    # header units need not have a corresponding command in this database.
    for entry in retained:
        args = entry["arguments"]
        directory = entry["directory"]
        for index, arg in enumerate(args):
            if arg.casefold() != "/reference":
                continue
            if index + 1 == len(args):
                raise ValueError("missing value after /reference")
            name, separator, value = args[index + 1].rpartition("=")
            path = canonical_path(directory, value)
            source = outputs.get(path)
            if source is None and os.path.basename(value).casefold().endswith(".ifc"):
                candidates = producers_by_name.get(os.path.basename(value), set())
                if len(candidates) == 1:
                    source = next(iter(candidates))
            if source is not None:
                base, output = producers[source]
                args[index + 1] = name + separator + (output if directory == base else os.path.join(base, output))

    with tempfile.NamedTemporaryFile(dir=destination.parent, delete=False) as temporary:
        staged = Path(temporary.name)
    try:
        with staged.open("w", encoding="utf-8", newline="\n") as file:
            json.dump(retained, file, ensure_ascii=False, indent=2)
            file.write("\n")
        staged.replace(destination)
    finally:
        staged.unlink(missing_ok=True)
    return duplicate_count, len(module_sources)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("database", type=Path, help="path to compile_commands.json")
    parser.add_argument("--output", type=Path, help="publish the validated database here")
    parser.add_argument("--prefer-dir", type=Path, help="prefer IFCs under this target's autogen directory")
    arguments = parser.parse_args()

    try:
        duplicate_count, module_count = normalize(
            arguments.database, arguments.output or arguments.database, arguments.prefer_dir
        )
    except (OSError, ValueError, json.JSONDecodeError) as error:
        parser.error(str(error))

    print(
        "[xrgui.gen_cdb] complete: "
        f"{duplicate_count} duplicate interface entries removed; "
        f"{module_count} unique module interfaces"
    )


if __name__ == "__main__":
    main()
