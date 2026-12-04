mdb-schema -T Decimals --no-not-null --no-default-values --no-indexes --no-relations test/data/decimal.accdb postgres | sed -n '/^CREATE TABLE/,$p'
