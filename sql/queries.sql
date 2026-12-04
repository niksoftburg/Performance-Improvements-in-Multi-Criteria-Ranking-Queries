SELECT id, x, y, 0.5 * x + 0.5 * y AS score
FROM hotels NOT INDEXED
ORDER BY (0.5 * x + 0.5 * y), id
LIMIT 20;

SELECT id, x, y, 0.5 * x + 0.5 * y AS score
FROM hotels INDEXED BY score_idx
ORDER BY (0.5 * x + 0.5 * y), id
LIMIT 20;

SELECT h.id, h.x, h.y
FROM hotels AS h NOT INDEXED
WHERE NOT EXISTS (
    SELECT 1
    FROM hotels AS d NOT INDEXED
    WHERE d.x <= h.x AND d.y <= h.y
      AND (d.x < h.x OR d.y < h.y)
);

SELECT h.id, h.x, h.y
FROM hotels AS h NOT INDEXED
WHERE NOT EXISTS (
    SELECT 1
    FROM hotels AS d INDEXED BY xy_idx
    WHERE d.x <= h.x AND d.y <= h.y
      AND (d.x < h.x OR d.y < h.y)
);
