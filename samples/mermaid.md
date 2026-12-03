# Mermaid diagrams

## Flowchart
```mermaid
flowchart LR
    A[Start åäö] --> B{Choice}
    B -->|Yes| C[Do it]
    B -->|No| D[Skip it]
```
## Sequence
```mermaid
sequenceDiagram
    Alice->>Bob: Hello
    Bob-->>Alice: Hi
```
## Class
```mermaid
classDiagram
    Animal <|-- Dog
    Animal : +int age
```
## State
```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Busy
    Busy --> [*]
```
## Entity
```mermaid
erDiagram
    USER ||--o{ ORDER : places
```
## Gantt
```mermaid
gantt
    title Plan
    dateFormat YYYY-MM-DD
    section One
    Task A :a1, 2026-01-01, 10d
    Task B :after a1, 5d
```
## Pie
```mermaid
pie title Pets
    "Dogs" : 3
    "Cats" : 2
```
## Git
```mermaid
gitGraph
    commit
    branch dev
    commit
    checkout main
    merge dev
```
## Mindmap
```mermaid
mindmap
  root((Root))
    One
    Two
```
## Timeline
```mermaid
timeline
    title History
    2025 : First
    2026 : Second
```
## Broken on purpose
```mermaid
flowchart LR
    A[[[ -->
```
