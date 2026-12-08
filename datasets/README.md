# Datasets

Market data files are **never committed** to this repository. They are large
(gigabytes) and come with the provider's own terms of use.

## Nasdaq TotalView-ITCH 5.0 sample files

Nasdaq publishes sample ITCH 5.0 files at <https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/>.
Check Nasdaq's terms before using or sharing them.

Recommended starting file: `12302019.NASDAQ_ITCH50.gz` (about 3.5 GB compressed,
trading day 30 December 2019), with its `.md5sum` file for verification.

```bash
mkdir -p datasets/raw && cd datasets/raw
wget "https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/12302019.NASDAQ_ITCH50.gz"
wget "https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/12302019.NASDAQ_ITCH50.gz.md5sum"
cat 12302019.NASDAQ_ITCH50.gz.md5sum
md5sum 12302019.NASDAQ_ITCH50.gz     # the two hashes must match
```

Stream it through the tools without writing the much larger uncompressed file to disk:

```bash
zcat datasets/raw/12302019.NASDAQ_ITCH50.gz | ./build/apex_itch_stats -
```

`datasets/raw/` is listed in `.gitignore`.
