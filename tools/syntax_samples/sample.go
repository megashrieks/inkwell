package main

import (
	"context"
	"errors"
	"fmt"
	"strings"
	"time"
)

// Item is one entry of the store.
type Item struct {
	ID    int64  `json:"id"`
	Name  string `json:"name,omitempty"`
	Price float64
}

type Store interface {
	Get(ctx context.Context, id int64) (*Item, error)
}

var ErrNotFound = errors.New("not found")

const (
	maxItems = 1 << 10
	timeout  = 2 * time.Second
	greeting = "hello\tworld\n"
)

type memStore struct {
	items map[int64]*Item
}

func (s *memStore) Get(ctx context.Context, id int64) (*Item, error) {
	select {
	case <-ctx.Done():
		return nil, ctx.Err()
	default:
	}
	item, ok := s.items[id]
	if !ok {
		return nil, fmt.Errorf("item %d: %w", id, ErrNotFound)
	}
	return item, nil
}

func main() {
	ctx, cancel := context.WithTimeout(context.Background(), timeout)
	defer cancel()
	store := &memStore{items: make(map[int64]*Item)}
	store.items[1] = &Item{ID: 1, Name: "pen", Price: 1.25}
	for i := 0; i < 3; i++ {
		go func(n int) { fmt.Println(n, 'x', 0x1F, 3.5e-1) }(i)
	}
	if item, err := store.Get(ctx, 1); err == nil {
		fmt.Printf("%s costs %.2f\n", strings.ToUpper(item.Name), item.Price)
	}
	raw := `raw \n string`
	_ = raw
	var ok bool = true && maxItems > 0 || false
	_ = ok
}
