"""The subset of JSON Schema that schemas/contracts.json uses, with no third-party package.

Supported keywords: type (a name or a list), properties, required, additionalProperties
(boolean only), items, enum, const, pattern, minItems, maxItems, minLength, minimum, maximum
and $ref to "#/$defs/<Name>". Anything else in a schema is ignored, so keep contracts.json to
these keywords or extend this file in the same change.
"""

import json
import re
from pathlib import Path

SCHEMA_PATH = Path(__file__).resolve().parent.parent / "schemas" / "contracts.json"

_TYPES = {
    "object": lambda v: isinstance(v, dict),
    "array": lambda v: isinstance(v, list),
    "string": lambda v: isinstance(v, str),
    # bool is an int in Python; JSON keeps them apart.
    "integer": lambda v: isinstance(v, int) and not isinstance(v, bool),
    "number": lambda v: isinstance(v, (int, float)) and not isinstance(v, bool),
    "boolean": lambda v: isinstance(v, bool),
    "null": lambda v: v is None,
}


def load_contracts(path=SCHEMA_PATH):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def validate(value, definition, contracts=None):
    """Validate value against contracts["$defs"][definition]; return a list of error strings."""
    contracts = contracts or load_contracts()
    errors = []
    _check(value, {"$ref": "#/$defs/" + definition}, contracts, "$", errors)
    return errors


def _resolve(ref, contracts):
    prefix = "#/$defs/"
    if not ref.startswith(prefix):
        raise ValueError("unsupported $ref %r" % ref)
    return contracts["$defs"][ref[len(prefix):]]


def _check(value, schema, contracts, where, errors):
    if "$ref" in schema:
        schema = _resolve(schema["$ref"], contracts)

    if "type" in schema:
        names = schema["type"] if isinstance(schema["type"], list) else [schema["type"]]
        if not any(_TYPES[n](value) for n in names):
            errors.append("%s: expected %s, got %s" % (where, " or ".join(names), type(value).__name__))
            return
    if "const" in schema and value != schema["const"]:
        errors.append("%s: must be %r" % (where, schema["const"]))
    if "enum" in schema and value not in schema["enum"]:
        errors.append("%s: %r is not one of %s" % (where, value, schema["enum"]))

    if isinstance(value, str):
        if len(value) < schema.get("minLength", 0):
            errors.append("%s: must not be empty" % where)
        if "pattern" in schema and not re.search(schema["pattern"], value):
            errors.append("%s: %r does not match %s" % (where, value, schema["pattern"]))
    if _TYPES["number"](value):
        if "minimum" in schema and value < schema["minimum"]:
            errors.append("%s: %r is below %r" % (where, value, schema["minimum"]))
        if "maximum" in schema and value > schema["maximum"]:
            errors.append("%s: %r is above %r" % (where, value, schema["maximum"]))

    if isinstance(value, list):
        if len(value) < schema.get("minItems", 0):
            errors.append("%s: needs at least %d item(s)" % (where, schema["minItems"]))
        if "maxItems" in schema and len(value) > schema["maxItems"]:
            errors.append("%s: allows at most %d item(s)" % (where, schema["maxItems"]))
        if "items" in schema:
            for i, item in enumerate(value):
                _check(item, schema["items"], contracts, "%s[%d]" % (where, i), errors)

    if isinstance(value, dict):
        props = schema.get("properties", {})
        for key in schema.get("required", []):
            if key not in value:
                errors.append("%s: missing required field %r" % (where, key))
        if schema.get("additionalProperties") is False:
            for key in value:
                if key not in props:
                    errors.append("%s: unknown field %r" % (where, key))
        for key, sub in props.items():
            if key in value:
                _check(value[key], sub, contracts, "%s.%s" % (where, key), errors)
