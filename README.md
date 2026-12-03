This is a reference implementation for the paper [QuComm: Optimizing Collective Communication for Distributed Quantum Computing](https://dl.acm.org/doi/10.1145/3613424.3614253).

Feel free to report bugs. The source code documentation is ongoing.

**Notice:** There are many hardcoded parameters and options in the implementation. They may not be efficient for general DQC networks/benchmarks and may need additional tuning efforts.

To compile first and run the examples afterward:

```sh
make -j4
make -j4 qucomm_examples QUCOMM_JOBS=4
```

