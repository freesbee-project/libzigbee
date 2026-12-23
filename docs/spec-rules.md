# Rules for behaviour specifications

The specifications in this directory are the only channel between people who
have seen the reconstructed stack and people who write this one.

## A specification contains

- the purpose of each external function: parameters, return values, side effects, which callback or primitive follows, in which roles it exists;
- states, events that move between them, timers with units and values, retry limits;
- on-air frame formats and persistent (NV) record formats: field, offset, size, meaning;
- error codes and what triggers each; treatment of malformed input;
- meaning of the global data declared in `src/sdk` headers, and who may write it;
- references to the relevant section of a public standard, and every deviation from it;
- observable quirks peers or applications depend on, stated as observations;
- ownership: who frees a buffer, in which context a callback runs.

## A specification never contains

- C code, pseudocode, or prose that walks through a function body statement by statement;
- names of static functions, local variables, or internal globals, macros and types that are not in `src/sdk` or the open SDK sources;
- how the old code is split into internal functions, or the layout of its private structures;
- quoted comments from the old sources, or file and line references to them;
- incidental implementation choices. If only the outcome matters, state only the outcome.

An internal interface between layers is described as information that must pass
between them, not as a function to be called. Names from `src/sdk` may be used
freely. Write in English, tersely. Start each file with its sources by kind
(SDK headers, standard, observed behaviour), without quoting them.

When sources disagree: SDK headers, then the Zigbee specification, then the
behaviour of the Zephyr port, then that of the older library. Record the choice.
Behaviour that exists only because of Zephyr is left out.
